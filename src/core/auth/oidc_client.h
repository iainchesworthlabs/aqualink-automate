#pragma once

#include <chrono>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <string_view>

#include <boost/asio/awaitable.hpp>
#include <nlohmann/json.hpp>

#include "auth/external_profile.h"
#include "http/client/http_fetch.h"

namespace AqualinkAutomate::Auth
{

	//=========================================================================
	// OidcClient — sign-in through an OpenID Connect provider: authorization
	// code flow with PKCE (docs/auth-redesign.md §6, Slice 4).
	//
	//     Start()             -> where to send the browser
	//     Finish(code, state) -> who came back
	//
	// Start() keeps the state, nonce and PKCE verifier here until Finish()
	// consumes them, once.  The CALLER must check that the browser that comes
	// back is the one that started, or an attacker can sign a victim in to the
	// attacker's account: the web UI compares `State` with its own copy.
	//
	// Runs on the kernel executor only; not thread-safe.
	//=========================================================================
	class OidcClient
	{
	public:
		struct Config
		{
			std::string Issuer{};
			std::string ClientId{};
			std::string ClientSecret{};			// Empty: a public client, PKCE only.
			std::string RedirectUri{};
			std::string Scopes{ "openid profile" };
			std::string UsernameClaim{ "preferred_username" };
			std::string GroupsClaim{ "groups" };
			GroupMapping Groups{};

			std::function<std::chrono::system_clock::time_point()> Now{ []() { return std::chrono::system_clock::now(); } };
		};

		// On failure `Error` holds a diagnostic for the log, not for the client.
		struct StartResult
		{
			std::string AuthorizationUrl{};
			std::string State{};
			std::string Error{};
		};

		struct FinishResult
		{
			std::optional<ExternalProfile> Profile{};
			std::string Error{};
		};

		struct Failure
		{
			std::string Reason{};
			std::chrono::system_clock::time_point When{};
		};

	public:
		OidcClient(Config config, HTTP::Client::FetchFn fetch);

		boost::asio::awaitable<StartResult> Start();
		boost::asio::awaitable<FinishResult> Finish(std::string code, std::string state);

		// Why the latest sign-in failed, for an administrator; empty once one works.
		// A made-up state is not recorded, so a stranger cannot fill this in.
		const std::optional<Failure>& LastFailure() const { return m_LastFailure; }

	private:
		// The parts of the discovery document this client uses.
		struct ProviderMetadata
		{
			std::string AuthorizationEndpoint{};
			std::string TokenEndpoint{};
			std::string JwksUri{};
			std::string UserinfoEndpoint{};		// Empty when not offered.
			bool SecretInBody{ false };			// client_secret_post, when basic is not offered.
		};

		struct PendingSignIn
		{
			std::string Nonce{};
			std::string CodeVerifier{};
			std::chrono::system_clock::time_point ExpiresAt{};
		};

		boost::asio::awaitable<ProviderMetadata> Discover();
		boost::asio::awaitable<nlohmann::json> FetchJson(HTTP::Client::FetchRequest request, std::string_view what);
		boost::asio::awaitable<nlohmann::json> RedeemCode(ProviderMetadata metadata, std::string code, std::string code_verifier);
		boost::asio::awaitable<ExternalProfile> IdentifyUser(std::string code, PendingSignIn pending);

		ExternalProfile MakeProfile(const nlohmann::json& claims) const;
		void MakeRoomForPending();

	private:
		Config m_Config;
		HTTP::Client::FetchFn m_Fetch;

		std::optional<ProviderMetadata> m_Metadata{};
		std::chrono::system_clock::time_point m_MetadataExpiresAt{};

		std::optional<Failure> m_LastFailure{};

		std::map<std::string, PendingSignIn, std::less<>> m_Pending{};
	};

}
// namespace AqualinkAutomate::Auth
