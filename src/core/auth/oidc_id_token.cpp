#include <algorithm>
#include <exception>
#include <format>
#include <string_view>
#include <vector>

#include <jwt-cpp/traits/nlohmann-json/traits.h>

#include "auth/oidc_id_token.h"

namespace AqualinkAutomate::Auth
{

	namespace
	{
		using JwtTraits = jwt::traits::nlohmann_json;

		struct InjectedClock
		{
			std::function<std::chrono::system_clock::time_point()> Now;

			std::chrono::system_clock::time_point now() const
			{
				return Now();
			}
		};

		using Verifier = jwt::verifier<InjectedClock, JwtTraits>;

		std::string TextOf(const nlohmann::json& object, const char* name)
		{
			const auto it = object.find(name);
			return ((object.end() != it) && it->is_string()) ? it->get<std::string>() : std::string{};
		}

		// The key type an algorithm needs; empty for one that is not accepted.
		std::string_view KeyTypeFor(std::string_view algorithm)
		{
			if (("RS256" == algorithm) || ("RS384" == algorithm) || ("RS512" == algorithm) || ("PS256" == algorithm) || ("PS384" == algorithm) || ("PS512" == algorithm))
			{
				return "RSA";
			}

			if (("ES256" == algorithm) || ("ES384" == algorithm) || ("ES512" == algorithm))
			{
				return "EC";
			}

			return {};
		}

		std::optional<nlohmann::json> FindKey(const nlohmann::json& jwks, const std::string& algorithm, const std::string& key_id)
		{
			const auto keys = jwks.find("keys");

			if ((jwks.end() == keys) || !keys->is_array())
			{
				return std::nullopt;
			}

			std::vector<nlohmann::json> usable;

			for (const auto& key : *keys)
			{
				if (!key.is_object() || (TextOf(key, "kty") != KeyTypeFor(algorithm)))
				{
					continue;
				}

				const auto use = TextOf(key, "use");
				const auto key_algorithm = TextOf(key, "alg");

				if ((!use.empty() && ("sig" != use)) || (!key_algorithm.empty() && (algorithm != key_algorithm)))
				{
					continue;
				}

				if (!key_id.empty() && (TextOf(key, "kid") != key_id))
				{
					continue;
				}

				usable.push_back(key);
			}

			// Without a key id the choice must be unambiguous.
			if (usable.empty() || (key_id.empty() && (1 != usable.size())))
			{
				return std::nullopt;
			}

			return usable.front();
		}

		void AllowAlgorithm(Verifier& verifier, const std::string& algorithm, const nlohmann::json& key)
		{
			const auto pem = ("RSA" == KeyTypeFor(algorithm))
				? jwt::helper::create_public_key_from_rsa_components(TextOf(key, "n"), TextOf(key, "e"))
				: jwt::helper::create_public_key_from_ec_components(TextOf(key, "crv"), TextOf(key, "x"), TextOf(key, "y"));

			if ("RS256" == algorithm) { verifier.allow_algorithm(jwt::algorithm::rs256{ pem }); }
			else if ("RS384" == algorithm) { verifier.allow_algorithm(jwt::algorithm::rs384{ pem }); }
			else if ("RS512" == algorithm) { verifier.allow_algorithm(jwt::algorithm::rs512{ pem }); }
			else if ("PS256" == algorithm) { verifier.allow_algorithm(jwt::algorithm::ps256{ pem }); }
			else if ("PS384" == algorithm) { verifier.allow_algorithm(jwt::algorithm::ps384{ pem }); }
			else if ("PS512" == algorithm) { verifier.allow_algorithm(jwt::algorithm::ps512{ pem }); }
			else if ("ES256" == algorithm) { verifier.allow_algorithm(jwt::algorithm::es256{ pem }); }
			else if ("ES384" == algorithm) { verifier.allow_algorithm(jwt::algorithm::es384{ pem }); }
			else if ("ES512" == algorithm) { verifier.allow_algorithm(jwt::algorithm::es512{ pem }); }
		}
	}
	// anonymous namespace

	std::optional<nlohmann::json> VerifyIdToken(const std::string& token, const nlohmann::json& jwks, const IdTokenExpectations& expected, std::string& error)
	{
		const auto fail = [&error](std::string reason) -> std::optional<nlohmann::json>
		{
			error = std::move(reason);
			return std::nullopt;
		};

		try
		{
			const auto decoded = jwt::decode<JwtTraits>(token);
			const auto algorithm = decoded.has_algorithm() ? decoded.get_algorithm() : std::string{};

			if (KeyTypeFor(algorithm).empty())
			{
				return fail(std::format("ID token algorithm '{}' is not accepted", algorithm));
			}

			const auto key = FindKey(jwks, algorithm, decoded.has_key_id() ? decoded.get_key_id() : std::string{});

			if (!key.has_value())
			{
				return fail("the provider publishes no key that fits the ID token");
			}

			// jwt-cpp checks exp only when it is there; the specification requires it.
			if (!decoded.has_expires_at())
			{
				return fail("ID token has no expiry");
			}

			auto verifier = jwt::verify<InjectedClock, JwtTraits>(InjectedClock{ expected.Now });
			AllowAlgorithm(verifier, algorithm, *key);
			verifier
				.with_issuer(expected.Issuer)
				.with_audience(expected.ClientId)
				.leeway(static_cast<std::size_t>(expected.Leeway.count()))
				.verify(decoded);

			auto claims = nlohmann::json::parse(decoded.get_payload());

			// A token issued to several clients must name this one as the party it was
			// issued to.
			const bool several_audiences = claims["aud"].is_array() && (claims["aud"].size() > 1);

			if ((several_audiences || claims.contains("azp")) && (TextOf(claims, "azp") != expected.ClientId))
			{
				return fail("ID token was issued to another client");
			}

			if (expected.Nonce.empty() || (TextOf(claims, "nonce") != expected.Nonce))
			{
				return fail("ID token does not belong to this sign-in (nonce)");
			}

			if (TextOf(claims, "sub").empty())
			{
				return fail("ID token names no user");
			}

			return claims;
		}
		catch (const std::exception& ex)
		{
			return fail(std::format("ID token is not valid: {}", ex.what()));
		}
	}

}
// namespace AqualinkAutomate::Auth
