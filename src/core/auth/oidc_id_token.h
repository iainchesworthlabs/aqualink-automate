#pragma once

#include <chrono>
#include <functional>
#include <optional>
#include <string>

#include <nlohmann/json.hpp>

namespace AqualinkAutomate::Auth
{

	//=========================================================================
	// Validation of an OpenID Connect ID token (OpenID Connect Core 1.0
	// §3.1.3.7) against the provider's published keys (JWKS, RFC 7517).
	//
	// Only asymmetric algorithms are accepted (RS/PS/ES 256, 384 and 512), and
	// the algorithm must fit the key type, so a token cannot turn a public key
	// into an HMAC secret or ask for no signature.
	//=========================================================================

	struct IdTokenExpectations
	{
		std::string Issuer{};
		std::string ClientId{};
		std::string Nonce{};
		std::chrono::seconds Leeway{ 60 };
		std::function<std::chrono::system_clock::time_point()> Now{ []() { return std::chrono::system_clock::now(); } };
	};

	// The token's claims, or std::nullopt with a diagnostic in `error` (for the
	// log, never for the client).
	std::optional<nlohmann::json> VerifyIdToken(const std::string& token, const nlohmann::json& jwks, const IdTokenExpectations& expected, std::string& error);

}
// namespace AqualinkAutomate::Auth
