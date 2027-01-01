#include <algorithm>
#include <cctype>
#include <format>
#include <source_location>
#include <utility>

#include <magic_enum/magic_enum.hpp>

#include "auth/session_service.h"
#include "logging/logging.h"
#include "profiling/factories/profiling_unit_factory.h"

using namespace AqualinkAutomate::Logging;

namespace AqualinkAutomate::Auth
{

	namespace
	{
		std::string LowercaseKey(std::string_view username)
		{
			std::string key;
			key.reserve(username.size());

			for (const unsigned char ch : username)
			{
				key.push_back(static_cast<char>(std::tolower(ch)));
			}

			return key;
		}

		AuditEvent MakeAuthEvent(std::string_view action, std::string_view subject_id, std::string_view decision, std::string_view peer_ip, std::string_view detail, SubjectProvider provider = SubjectProvider::Local)
		{
			AuditEvent event;
			event.SubjectId = std::string{ subject_id };
			event.Provider = std::string{ magic_enum::enum_name(provider) };
			event.Action = std::string{ action };
			event.Decision = std::string{ decision };
			event.PeerIp = std::string{ peer_ip };
			event.Detail = std::string{ detail };
			return event;
		}
	}
	// anonymous namespace

	SessionService::SessionService(std::shared_ptr<UserStore> users,
		std::shared_ptr<GroupStore> groups,
		std::shared_ptr<SessionStore> sessions,
		std::shared_ptr<JwtCodec> codec,
		Utility::OffloadPool& offload,
		AuditLog& audit,
		Config config) :
		m_Users(std::move(users)),
		m_Groups(std::move(groups)),
		m_Sessions(std::move(sessions)),
		m_Codec(std::move(codec)),
		m_Offload(offload),
		m_Audit(audit),
		m_Config(std::move(config)),
		// Same cost parameters as real hashes, so an unknown-username failure
		// takes as long as a wrong-password failure (no account enumeration).
		m_DecoyHash(PasswordHasher::Hash("decoy-password-for-timing-equalisation", m_Config.HashParams))
	{
	}

	void SessionService::Login(std::string username, std::string password, std::string peer_ip, std::string user_agent, boost::asio::any_io_executor executor, LoginCompletion completion)
	{
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("SessionService::Login", std::source_location::current());

		const auto username_key = LowercaseKey(username);

		if (IsLockedOut(username_key))
		{
			m_Audit.Record(MakeAuthEvent("auth.login", username, "failure", peer_ip, "account locked out"));

			LoginResult result;
			result.LockedOut = true;
			result.Error = "Too many failed attempts; try again later";

			completion(std::move(result));
			return;
		}

		const auto user = m_Users->FindByUsername(username);
		const bool usable = user.has_value() && !user->Disabled && !user->PasswordHash.empty();

		// The verify ALWAYS runs (against the decoy when the account is not
		// usable) so timing does not reveal whether the username exists.
		const std::string hash = usable ? user->PasswordHash : m_DecoyHash;

		m_Offload.Run(std::move(executor),
			[password = std::move(password), hash]() { return PasswordHasher::Verify(password, hash); },
			[this, usable, user, username = std::move(username), username_key, peer_ip = std::move(peer_ip), user_agent = std::move(user_agent), completion = std::move(completion)](bool verified) mutable
			{
				if (!usable || !verified)
				{
					RecordFailure(username_key);
					m_Audit.Record(MakeAuthEvent("auth.login", username, "failure", peer_ip, usable ? "wrong password" : "unknown, disabled or external account"));

					LoginResult result;
					result.Error = "Invalid username or password";

					completion(std::move(result));
					return;
				}

				m_Failures.erase(username_key);

				FinishLogin(verified, *user, peer_ip, std::move(user_agent), completion);
			});
	}

	void SessionService::FinishLogin(bool /*verified*/, const UserRecord& user, const std::string& peer_ip, std::string user_agent, const LoginCompletion& completion)
	{
		const auto now_unix = NowUnix();
		const auto refresh_expiry = now_unix + m_Config.RefreshTtl.count();

		LoginResult result;
		result.Success = true;
		result.AccessToken = MintAccessToken(user);
		result.RefreshToken = m_Sessions->Create(user.Id, refresh_expiry, std::move(user_agent), peer_ip, now_unix, result.SessionId);

		m_Audit.Record(MakeAuthEvent("auth.login", user.Id, "success", peer_ip, std::format("session {}", result.SessionId)));

		completion(std::move(result));
	}

	void SessionService::EnableProvider(SubjectProvider provider)
	{
		m_EnabledProviders.insert(provider);
	}

	SessionService::LoginResult SessionService::LoginExternal(const ExternalProfile& profile, std::string peer_ip, std::string user_agent)
	{
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("SessionService::LoginExternal", std::source_location::current());

		const auto provider = profile.Identity.Provider;

		const auto fail = [&](std::string error)
		{
			m_Audit.Record(MakeAuthEvent("auth.login", profile.Username, "failure", peer_ip, error, provider));

			LoginResult result;
			result.Error = std::move(error);
			return result;
		};

		if (!m_EnabledProviders.contains(provider))
		{
			return fail("Sign-in provider is not enabled");
		}

		std::string error;
		const auto user = FindOrCreateExternal(profile, error);

		if (!user.has_value())
		{
			return fail(std::move(error));
		}

		if (user->Disabled)
		{
			return fail("Account is disabled");
		}

		const auto now_unix = NowUnix();

		LoginResult result;
		result.Success = true;
		result.AccessToken = MintAccessToken(*user, provider);
		result.RefreshToken = m_Sessions->Create(user->Id, now_unix + m_Config.ExternalSessionTtl.count(), std::move(user_agent), peer_ip, now_unix, result.SessionId, provider);

		m_Audit.Record(MakeAuthEvent("auth.login", user->Id, "success", peer_ip, std::format("session {}", result.SessionId), provider));

		return result;
	}

	std::optional<UserRecord> SessionService::FindOrCreateExternal(const ExternalProfile& profile, std::string& error)
	{
		if (auto existing = m_Users->FindByExternalIdentity(profile.Identity); existing.has_value())
		{
			if (existing->ProviderGroups == profile.Groups)
			{
				return existing;
			}

			existing->ProviderGroups = profile.Groups;

			if (!m_Users->Update(*existing, m_Groups->Registry(), error))
			{
				return std::nullopt;
			}

			// D15: tokens issued with the old groups go stale at once.
			m_Users->BumpTokenVersion(existing->Id);

			return m_Users->FindById(existing->Id);
		}

		UserRecord user;
		user.Username = profile.Username;
		user.External = profile.Identity;
		user.ProviderGroups = profile.Groups;

		if (m_Users->FindByUsername(user.Username).has_value())
		{
			user.Username = std::format("{} ({})", profile.Username, magic_enum::enum_name(profile.Identity.Provider));
		}

		if (!m_Users->Create(std::move(user), error))
		{
			return std::nullopt;
		}

		const auto created = m_Users->FindByExternalIdentity(profile.Identity);

		m_Audit.Record(MakeAuthEvent("auth.user_created", created->Id, "success", "", "first external sign-in", profile.Identity.Provider));

		return created;
	}

	SessionService::RefreshResult SessionService::Refresh(const std::string& refresh_token, std::string_view peer_ip)
	{
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("SessionService::Refresh", std::source_location::current());

		RefreshResult result;

		const auto rotation = m_Sessions->Rotate(refresh_token, NowUnix());

		if (rotation.ReuseDetected)
		{
			// Stolen-token tripwire: the session is already gone; make the
			// incident loud on the audit trail.
			m_Audit.Record(MakeAuthEvent("auth.refresh", rotation.UserId, "failure", peer_ip, std::format("rotated-out refresh token replayed; session {} revoked", rotation.SessionId), rotation.Provider));

			result.Error = "Session revoked";
			return result;
		}

		if (!rotation.Success)
		{
			result.Error = "Invalid or expired session";
			return result;
		}

		auto access_token = MintForRotation(rotation);

		if (!access_token.has_value())
		{
			// The account went away/disabled while the session lived on.
			m_Sessions->RevokeById(rotation.SessionId);
			m_Audit.Record(MakeAuthEvent("auth.refresh", rotation.UserId, "failure", peer_ip, "account missing or disabled, or provider turned off", rotation.Provider));

			result.Error = "Invalid or expired session";
			return result;
		}

		result.Success = true;
		result.AccessToken = std::move(*access_token);
		result.RefreshToken = rotation.NewRefreshSecret;

		return result;
	}

	std::optional<std::string> SessionService::MintForRotation(const SessionStore::RotateResult& rotation) const
	{
		using enum SubjectProvider;

		switch (rotation.Provider)
		{
		case KioskPin:
			return m_KioskMinter ? m_KioskMinter() : std::nullopt;

		case Local:
		case Oidc:
		case Proxy:
			if (!m_EnabledProviders.contains(rotation.Provider))
			{
				return std::nullopt;
			}

			if (const auto user = m_Users->FindById(rotation.UserId); user.has_value() && !user->Disabled)
			{
				return MintAccessToken(*user, rotation.Provider);
			}

			return std::nullopt;

		case Anonymous:
		case ApiKey:
			break;
		}

		return std::nullopt;   // Never opens a session.
	}

	void SessionService::SetKioskMinter(AccessTokenMinter minter)
	{
		m_KioskMinter = std::move(minter);
	}

	bool SessionService::Logout(const std::string& refresh_token, std::string_view peer_ip)
	{
		const bool revoked = m_Sessions->RevokeByRefresh(refresh_token);

		if (revoked)
		{
			m_Audit.Record(MakeAuthEvent("auth.logout", "-", "success", peer_ip, ""));
		}

		return revoked;
	}

	std::size_t SessionService::LogoutAll(std::string_view user_id, std::string_view peer_ip)
	{
		const auto dropped = m_Sessions->RevokeAllForUser(user_id);

		// Bump tokver even when no refresh sessions existed: outstanding ACCESS
		// tokens must die too (D15 immediate propagation).
		m_Users->BumpTokenVersion(user_id);

		m_Audit.Record(MakeAuthEvent("auth.logout_all", user_id, "success", peer_ip, std::format("{} sessions revoked", dropped)));

		return dropped;
	}

	bool SessionService::DisableUser(std::string_view user_id, std::string& error)
	{
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("SessionService::DisableUser", std::source_location::current());

		auto user = m_Users->FindById(user_id);

		if (!user.has_value())
		{
			error = "User not found";
			return false;
		}

		user->Disabled = true;

		if (!m_Users->Update(*user, m_Groups->Registry(), error))
		{
			return false;   // e.g. last-admin protection.
		}

		m_Users->BumpTokenVersion(user_id);
		m_Sessions->RevokeAllForUser(user_id);

		m_Audit.Record(MakeAuthEvent("auth.user_disabled", user_id, "success", "", ""));

		return true;
	}

	std::string SessionService::MintAccessToken(const UserRecord& user, SubjectProvider provider) const
	{
		// Re-read the record so the tokver claim reflects any bump between the
		// caller's snapshot and now.
		const auto current = m_Users->FindById(user.Id);
		const auto& record = current.has_value() ? *current : user;

		TokenClaims claims;
		claims.Subject = record.Id;
		claims.Provider = provider;
		claims.TokenVersion = record.TokenVersion;
		claims.Groups = record.EffectiveGroups();
		claims.Entitlements = m_Groups->Registry().ResolveEffectiveEntitlements(record.DirectEntitlements, claims.Groups).ToStrings();

		return m_Codec->Sign(claims);
	}

	void SessionService::RecordFailure(const std::string& username_key)
	{
		const auto now = m_Config.Now();
		auto& entry = m_Failures[username_key];

		if ((now - entry.LastFailure) > m_Config.FailureWindow)
		{
			entry.Count = 0;
		}
		entry.LastFailure = now;

		if (++entry.Count >= m_Config.MaxFailuresPerAccount)
		{
			entry.LockedUntil = now + m_Config.AccountLockout;
			entry.Count = 0;

			m_Audit.Record(MakeAuthEvent("auth.lockout", username_key, "failure", "", std::format("account locked for {}s after repeated failures", m_Config.AccountLockout.count())));
		}
	}

	bool SessionService::IsLockedOut(const std::string& username_key)
	{
		const auto it = m_Failures.find(username_key);

		return (it != m_Failures.end()) && (m_Config.Now() < it->second.LockedUntil);
	}

	std::int64_t SessionService::NowUnix() const
	{
		return std::chrono::duration_cast<std::chrono::seconds>(m_Config.Now().time_since_epoch()).count();
	}

}
// namespace AqualinkAutomate::Auth
