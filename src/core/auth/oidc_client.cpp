#include <algorithm>
#include <array>
#include <cstdint>
#include <exception>
#include <format>
#include <source_location>
#include <stdexcept>
#include <utility>
#include <vector>

#include <boost/url/encode.hpp>
#include <boost/url/rfc/unreserved_chars.hpp>
#include <boost/url/url.hpp>
#include <openssl/sha.h>
#include <sodium.h>

#include "auth/oidc_client.h"
#include "auth/oidc_id_token.h"
#include "profiling/factories/profiling_unit_factory.h"

namespace asio = boost::asio;

namespace AqualinkAutomate::Auth
{

	namespace
	{
		constexpr std::chrono::minutes METADATA_LIFETIME{ 10 };
		constexpr std::chrono::minutes SIGN_IN_TIMEOUT{ 10 };

		// Anyone can start a sign-in, so the memory it takes is bounded.
		constexpr std::size_t MAX_PENDING{ 256 };

		constexpr std::size_t MAX_USERNAME_LENGTH{ 256 };

		std::string Base64Url(const unsigned char* data, std::size_t size)
		{
			std::string text(sodium_base64_encoded_len(size, sodium_base64_VARIANT_URLSAFE_NO_PADDING), '\0');
			sodium_bin2base64(text.data(), text.size(), data, size, sodium_base64_VARIANT_URLSAFE_NO_PADDING);
			text.pop_back();    // The terminating NUL.
			return text;
		}

		// 256 random bits: 43 characters, the least a PKCE verifier may have.
		std::string RandomToken()
		{
			std::array<unsigned char, 32> bytes{};
			randombytes_buf(bytes.data(), bytes.size());
			return Base64Url(bytes.data(), bytes.size());
		}

		std::string CodeChallenge(const std::string& verifier)
		{
			std::array<unsigned char, SHA256_DIGEST_LENGTH> digest{};
			SHA256(reinterpret_cast<const unsigned char*>(verifier.data()), verifier.size(), digest.data());
			return Base64Url(digest.data(), digest.size());
		}

		std::string UrlEncode(std::string_view text)
		{
			return boost::urls::encode(text, boost::urls::unreserved_chars);
		}

		std::string FormEncode(const std::vector<std::pair<std::string, std::string>>& fields)
		{
			std::string form;

			for (const auto& [name, value] : fields)
			{
				form += std::format("{}{}={}", form.empty() ? "" : "&", name, UrlEncode(value));
			}

			return form;
		}

		std::string TextOf(const nlohmann::json& object, const std::string& name)
		{
			const auto it = object.find(name);
			return ((object.end() != it) && it->is_string()) ? it->get<std::string>() : std::string{};
		}
	}
	// anonymous namespace

	OidcClient::OidcClient(Config config, HTTP::Client::FetchFn fetch) :
		m_Config(std::move(config)),
		m_Fetch(std::move(fetch))
	{
		if (sodium_init() < 0)
		{
			throw std::runtime_error("libsodium could not be initialised");
		}
	}

	asio::awaitable<OidcClient::StartResult> OidcClient::Start()
	{
		StartResult result;

		try
		{
			const auto metadata = co_await Discover();

			const auto state = RandomToken();
			PendingSignIn pending{ .Nonce = RandomToken(), .CodeVerifier = RandomToken(), .ExpiresAt = m_Config.Now() + SIGN_IN_TIMEOUT };

			boost::urls::url url{ metadata.AuthorizationEndpoint };
			auto params = url.params();
			params.append({ "response_type", "code" });
			params.append({ "client_id", m_Config.ClientId });
			params.append({ "redirect_uri", m_Config.RedirectUri });
			params.append({ "scope", m_Config.Scopes });
			params.append({ "state", state });
			params.append({ "nonce", pending.Nonce });
			params.append({ "code_challenge", CodeChallenge(pending.CodeVerifier) });
			params.append({ "code_challenge_method", "S256" });

			MakeRoomForPending();
			m_Pending.emplace(state, std::move(pending));

			result.AuthorizationUrl = std::string{ url.buffer() };
			result.State = state;
		}
		catch (const std::exception& ex)
		{
			result.Error = ex.what();
			m_LastFailure = Failure{ .Reason = result.Error, .When = m_Config.Now() };
		}

		co_return result;
	}

	asio::awaitable<OidcClient::FinishResult> OidcClient::Finish(std::string code, std::string state)
	{
		FinishResult result;

		// Taken out before the first suspension, so a state works only once.
		auto pending = m_Pending.extract(state);

		if (pending.empty() || (pending.mapped().ExpiresAt <= m_Config.Now()))
		{
			result.Error = "unknown or expired sign-in";
			co_return result;
		}

		try
		{
			result.Profile = co_await IdentifyUser(std::move(code), std::move(pending.mapped()));
			m_LastFailure.reset();
		}
		catch (const std::exception& ex)
		{
			result.Error = ex.what();
			m_LastFailure = Failure{ .Reason = result.Error, .When = m_Config.Now() };
		}

		co_return result;
	}

	asio::awaitable<ExternalProfile> OidcClient::IdentifyUser(std::string code, PendingSignIn pending)
	{
		const auto metadata = co_await Discover();
		const auto tokens = co_await RedeemCode(metadata, std::move(code), std::move(pending.CodeVerifier));

		// Fetched for every sign-in: sign-ins are rare, and a key the provider has
		// just rotated in or withdrawn is then always handled.
		HTTP::Client::FetchRequest jwks_request;
		jwks_request.Url = metadata.JwksUri;
		const auto jwks = co_await FetchJson(std::move(jwks_request), "signing keys");

		IdTokenExpectations expected;
		expected.Issuer = m_Config.Issuer;
		expected.ClientId = m_Config.ClientId;
		expected.Nonce = std::move(pending.Nonce);
		expected.Now = m_Config.Now;

		std::string error;
		auto claims = VerifyIdToken(TextOf(tokens, "id_token"), jwks, expected, error);

		if (!claims.has_value())
		{
			throw std::runtime_error(error);
		}

		// Some providers (Authelia, for one) put the name and the groups only here.
		const auto access_token = TextOf(tokens, "access_token");
		const bool incomplete = !claims->contains(m_Config.UsernameClaim) || !claims->contains(m_Config.GroupsClaim);

		if (incomplete && !metadata.UserinfoEndpoint.empty() && !access_token.empty())
		{
			HTTP::Client::FetchRequest userinfo_request;
			userinfo_request.Url = metadata.UserinfoEndpoint;
			userinfo_request.Headers.emplace_back("Authorization", "Bearer " + access_token);
			const auto userinfo = co_await FetchJson(std::move(userinfo_request), "user information");

			// OpenID Connect Core 1.0 §5.3.2: without this check the answer could
			// describe another user.
			if (TextOf(userinfo, "sub") != TextOf(*claims, "sub"))
			{
				throw std::runtime_error("the user information is about another user");
			}

			for (const auto& [name, value] : userinfo.items())
			{
				if (!claims->contains(name))
				{
					(*claims)[name] = value;
				}
			}
		}

		co_return MakeProfile(*claims);
	}

	asio::awaitable<OidcClient::ProviderMetadata> OidcClient::Discover()
	{
		if (m_Metadata.has_value() && (m_Config.Now() < m_MetadataExpiresAt))
		{
			co_return *m_Metadata;
		}

		std::string base = m_Config.Issuer;

		if (base.ends_with('/'))
		{
			base.pop_back();
		}

		HTTP::Client::FetchRequest request;
		request.Url = base + "/.well-known/openid-configuration";
		const auto document = co_await FetchJson(std::move(request), "discovery document");

		if (const auto issuer = TextOf(document, "issuer"); issuer != m_Config.Issuer)
		{
			throw std::runtime_error(std::format("the provider calls itself '{}'; --oidc-issuer must be exactly that", issuer));
		}

		ProviderMetadata metadata;
		metadata.AuthorizationEndpoint = TextOf(document, "authorization_endpoint");
		metadata.TokenEndpoint = TextOf(document, "token_endpoint");
		metadata.JwksUri = TextOf(document, "jwks_uri");
		metadata.UserinfoEndpoint = TextOf(document, "userinfo_endpoint");

		for (const auto& url : { metadata.AuthorizationEndpoint, metadata.TokenEndpoint, metadata.JwksUri })
		{
			if (!HTTP::Client::IsConfidentialUrl(url))
			{
				throw std::runtime_error(std::format("the discovery document has a missing or insecure address ('{}')", url));
			}
		}

		if (const auto methods = document.find("token_endpoint_auth_methods_supported"); (document.end() != methods) && methods->is_array())
		{
			metadata.SecretInBody = !std::ranges::contains(*methods, nlohmann::json("client_secret_basic")) && std::ranges::contains(*methods, nlohmann::json("client_secret_post"));
		}

		m_Metadata = metadata;
		m_MetadataExpiresAt = m_Config.Now() + METADATA_LIFETIME;

		co_return metadata;
	}

	asio::awaitable<nlohmann::json> OidcClient::RedeemCode(ProviderMetadata metadata, std::string code, std::string code_verifier)
	{
		std::vector<std::pair<std::string, std::string>> fields{
			{ "grant_type", "authorization_code" },
			{ "code", std::move(code) },
			{ "redirect_uri", m_Config.RedirectUri },
			{ "code_verifier", std::move(code_verifier) } };

		HTTP::Client::FetchRequest request;
		request.Url = metadata.TokenEndpoint;

		if (m_Config.ClientSecret.empty() || metadata.SecretInBody)
		{
			fields.emplace_back("client_id", m_Config.ClientId);

			if (!m_Config.ClientSecret.empty())
			{
				fields.emplace_back("client_secret", m_Config.ClientSecret);
			}
		}
		else
		{
			// RFC 6749 §2.3.1: both parts are form-encoded before the base64.
			const auto credentials = UrlEncode(m_Config.ClientId) + ":" + UrlEncode(m_Config.ClientSecret);
			std::string encoded(sodium_base64_encoded_len(credentials.size(), sodium_base64_VARIANT_ORIGINAL), '\0');
			sodium_bin2base64(encoded.data(), encoded.size(), reinterpret_cast<const unsigned char*>(credentials.data()), credentials.size(), sodium_base64_VARIANT_ORIGINAL);
			encoded.pop_back();
			request.Headers.emplace_back("Authorization", "Basic " + encoded);
		}

		request.FormBody = FormEncode(fields);

		co_return co_await FetchJson(std::move(request), "tokens");
	}

	asio::awaitable<nlohmann::json> OidcClient::FetchJson(HTTP::Client::FetchRequest request, std::string_view what)
	{
		const std::string subject{ what };
		const auto response = co_await m_Fetch(std::move(request));

		auto body = nlohmann::json::parse(response.Body, nullptr, false);

		if (200 != response.Status)
		{
			// "error" is a fixed code (RFC 6749 §5.2), such as invalid_client.
			const auto code = body.is_object() ? TextOf(body, "error") : std::string{};
			throw std::runtime_error(std::format("the provider refused the request for its {} (HTTP {}{}{})", subject, response.Status, code.empty() ? "" : ", ", code.substr(0, 64)));
		}

		if (!body.is_object())
		{
			throw std::runtime_error(std::format("the provider's {} are not a JSON object", subject));
		}

		co_return body;
	}

	ExternalProfile OidcClient::MakeProfile(const nlohmann::json& claims) const
	{
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("OidcClient::MakeProfile", std::source_location::current());

		ExternalProfile profile;
		profile.Identity.Provider = SubjectProvider::Oidc;
		profile.Identity.Issuer = m_Config.Issuer;
		profile.Identity.Subject = TextOf(claims, "sub");

		// The name is only a label: the account is found by issuer and subject.
		for (const auto& claim : { m_Config.UsernameClaim, std::string{ "email" }, std::string{ "sub" } })
		{
			if (profile.Username = TextOf(claims, claim); !profile.Username.empty())
			{
				break;
			}
		}

		if (profile.Username.size() > MAX_USERNAME_LENGTH)
		{
			throw std::runtime_error("the user's name is too long");
		}

		std::vector<std::string_view> provider_groups;

		if (const auto groups = claims.find(m_Config.GroupsClaim); claims.end() != groups)
		{
			if (groups->is_string())
			{
				provider_groups.push_back(groups->get_ref<const std::string&>());
			}
			else if (groups->is_array())
			{
				for (const auto& group : *groups)
				{
					if (group.is_string())
					{
						provider_groups.push_back(group.get_ref<const std::string&>());
					}
				}
			}
		}

		profile.Groups = m_Config.Groups.Apply(provider_groups);

		return profile;
	}

	void OidcClient::MakeRoomForPending()
	{
		const auto now = m_Config.Now();
		std::erase_if(m_Pending, [now](const auto& entry) { return entry.second.ExpiresAt <= now; });

		if (m_Pending.size() >= MAX_PENDING)
		{
			m_Pending.erase(std::ranges::min_element(m_Pending, {}, [](const auto& entry) { return entry.second.ExpiresAt; }));
		}
	}

}
// namespace AqualinkAutomate::Auth
