#include <algorithm>
#include <array>
#include <iterator>
#include <source_location>
#include <stdexcept>
#include <string_view>

#include <boost/uuid/random_generator.hpp>
#include <boost/uuid/uuid_io.hpp>
#include <magic_enum/magic_enum.hpp>
#include <openssl/rand.h>

#include "auth/session_store.h"
#include "exceptions/exception_auth_storeerror.h"
#include "auth/auth_store_file.h"
#include "profiling/factories/profiling_unit_factory.h"

namespace AqualinkAutomate::Auth
{

	namespace
	{
		constexpr std::string_view REFRESH_PREFIX{ "art_" };
		constexpr std::size_t REFRESH_RANDOM_BYTES{ 32 };

		nlohmann::json ToJson(const SessionRecord& session)
		{
			return {
				{ "id", session.Id },
				{ "user_id", session.UserId },
				{ "refresh_sha256", session.RefreshDigest },
				{ "previous_sha256", session.PreviousDigest },
				{ "issued", session.IssuedUnix },
				{ "expiry", session.ExpiryUnix },
				{ "last_seen", session.LastSeenUnix },
				{ "user_agent", session.UserAgent },
				{ "peer_ip", session.PeerIp },
				{ "provider", magic_enum::enum_name(session.Provider) }
			};
		}

		SessionRecord FromJson(const nlohmann::json& json)
		{
			SessionRecord session;
			session.Id = json.value("id", "");
			session.UserId = json.value("user_id", "");
			session.RefreshDigest = json.value("refresh_sha256", "");
			session.PreviousDigest = json.value("previous_sha256", "");
			session.IssuedUnix = json.value("issued", std::int64_t{ 0 });
			session.ExpiryUnix = json.value("expiry", std::int64_t{ 0 });
			session.LastSeenUnix = json.value("last_seen", std::int64_t{ 0 });
			session.UserAgent = json.value("user_agent", "");
			session.PeerIp = json.value("peer_ip", "");
			// Absent in files written before providers were recorded: Local.  An
			// unrecognised name becomes Anonymous, which can never refresh.
			session.Provider = magic_enum::enum_cast<SubjectProvider>(json.value("provider", "Local")).value_or(SubjectProvider::Anonymous);
			return session;
		}
	}
	// anonymous namespace

	SessionStore SessionStore::Load(const std::filesystem::path& file)
	{
		SessionStore store;
		store.m_File = file;

		if (const auto document = LoadAuthStoreFile(file); document.has_value())
		{
			for (const auto& session_json : document->value("sessions", nlohmann::json::array()))
			{
				store.m_Sessions.push_back(FromJson(session_json));
			}
		}

		return store;
	}

	std::vector<SessionRecord> SessionStore::ForUser(std::string_view user_id) const
	{
		std::vector<SessionRecord> sessions;

		std::ranges::copy_if(m_Sessions, std::back_inserter(sessions), [&](const auto& session) { return session.UserId == user_id; });

		return sessions;
	}

	std::string SessionStore::Create(std::string user_id, std::int64_t expiry_unix, std::string user_agent, std::string peer_ip, std::int64_t now_unix, std::string& out_session_id, SubjectProvider provider)
	{
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("SessionStore::Create", std::source_location::current());

		// Every sign-in opens a session here, so this is where the expired ones are cleared out.
		PruneExpired(now_unix);

		const auto secret = GenerateSecret();

		SessionRecord session;
		session.Id = boost::uuids::to_string(boost::uuids::random_generator()());
		session.UserId = std::move(user_id);
		session.RefreshDigest = Sha256Hex(secret);
		session.IssuedUnix = now_unix;
		session.ExpiryUnix = expiry_unix;
		session.LastSeenUnix = now_unix;
		session.UserAgent = std::move(user_agent);
		session.PeerIp = std::move(peer_ip);
		session.Provider = provider;

		out_session_id = session.Id;

		m_Sessions.push_back(std::move(session));
		Save();

		return secret;
	}

	SessionStore::RotateResult SessionStore::Rotate(std::string_view presented_secret, std::int64_t now_unix)
	{
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("SessionStore::Rotate", std::source_location::current());

		RotateResult result;

		if (presented_secret.empty())
		{
			return result;
		}

		const auto digest = Sha256Hex(presented_secret);

		// A rotated-out secret being replayed is the stolen-token signature:
		// revoke the whole session and surface the incident.
		if (const auto reused = std::ranges::find_if(m_Sessions, [&](const auto& session) { return session.PreviousDigest == digest; }); reused != m_Sessions.end())
		{
			result.ReuseDetected = true;
			result.SessionId = reused->Id;
			result.UserId = reused->UserId;
			result.Provider = reused->Provider;

			m_Sessions.erase(reused);
			Save();

			return result;
		}

		const auto it = std::ranges::find_if(m_Sessions, [&](const auto& session) { return session.RefreshDigest == digest; });

		if (m_Sessions.end() == it)
		{
			return result;
		}

		if (now_unix >= it->ExpiryUnix)
		{
			m_Sessions.erase(it);
			Save();

			return result;
		}

		const auto new_secret = GenerateSecret();

		it->PreviousDigest = it->RefreshDigest;
		it->RefreshDigest = Sha256Hex(new_secret);
		it->LastSeenUnix = now_unix;

		result.Success = true;
		result.NewRefreshSecret = new_secret;
		result.SessionId = it->Id;
		result.UserId = it->UserId;
		result.Provider = it->Provider;

		Save();

		return result;
	}

	bool SessionStore::RevokeByRefresh(std::string_view presented_secret)
	{
		const auto digest = Sha256Hex(presented_secret);

		const auto removed = std::erase_if(m_Sessions, [&digest](const auto& session) { return session.RefreshDigest == digest; });

		if (removed > 0)
		{
			Save();
		}

		return removed > 0;
	}

	bool SessionStore::RevokeById(std::string_view session_id)
	{
		const auto removed = std::erase_if(m_Sessions, [&session_id](const auto& session) { return session.Id == session_id; });

		if (removed > 0)
		{
			Save();
		}

		return removed > 0;
	}

	std::size_t SessionStore::RevokeAllForUser(std::string_view user_id)
	{
		const auto removed = std::erase_if(m_Sessions, [&user_id](const auto& session) { return session.UserId == user_id; });

		if (removed > 0)
		{
			Save();
		}

		return removed;
	}

	void SessionStore::PruneExpired(std::int64_t now_unix)
	{
		const auto removed = std::erase_if(m_Sessions, [now_unix](const auto& session) { return now_unix >= session.ExpiryUnix; });

		if (removed > 0)
		{
			Save();
		}
	}

	void SessionStore::Save() const
	{
		nlohmann::json document;
		auto sessions = nlohmann::json::array();

		for (const auto& session : m_Sessions)
		{
			sessions.push_back(ToJson(session));
		}

		document["sessions"] = std::move(sessions);

		SaveAuthStoreFile(m_File, std::move(document));
	}

	std::string SessionStore::GenerateSecret()
	{
		static constexpr std::string_view HEX_DIGITS = "0123456789abcdef";

		std::array<std::uint8_t, REFRESH_RANDOM_BYTES> random_bytes;

		if (1 != RAND_bytes(random_bytes.data(), static_cast<int>(random_bytes.size())))
		{
			throw Exceptions::Auth_StoreError("OpenSSL RAND_bytes failed while generating a refresh token");
		}

		std::string secret{ REFRESH_PREFIX };
		secret.reserve(secret.size() + (random_bytes.size() * 2));

		for (const auto byte : random_bytes)
		{
			secret.push_back(HEX_DIGITS[byte >> 4]);
			secret.push_back(HEX_DIGITS[byte & 0x0F]);
		}

		return secret;
	}

}
// namespace AqualinkAutomate::Auth
