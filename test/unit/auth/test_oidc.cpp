#include <boost/test/unit_test.hpp>

#include <chrono>
#include <exception>
#include <functional>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include <boost/asio/awaitable.hpp>
#include <boost/asio/co_spawn.hpp>
#include <boost/asio/io_context.hpp>
#include <boost/asio/ip/tcp.hpp>
#include <boost/asio/write.hpp>
#include <boost/asio/read_until.hpp>
#include <boost/asio/streambuf.hpp>
#include <boost/url/parse.hpp>
#include <boost/url/url.hpp>
#include <jwt-cpp/traits/nlohmann-json/traits.h>
#include <nlohmann/json.hpp>
#include <openssl/bio.h>
#include <openssl/bn.h>
#include <openssl/core_names.h>
#include <openssl/ec.h>
#include <openssl/evp.h>
#include <openssl/pem.h>
#include <openssl/sha.h>

#include "auth/oidc_client.h"
#include "auth/oidc_id_token.h"
#include "http/client/http_fetch.h"
#include "mocks/mock_oidc_provider.h"

using namespace AqualinkAutomate;
using namespace std::chrono_literals;

namespace
{
	using JwtTraits = jwt::traits::nlohmann_json;
	using HTTP::Client::FetchRequest;
	using HTTP::Client::FetchResponse;

	template<typename T>
	T RunToEnd(boost::asio::awaitable<T> work)
	{
		boost::asio::io_context io_context;
		std::optional<T> value;
		std::exception_ptr failure;

		boost::asio::co_spawn(io_context, std::move(work), [&](std::exception_ptr ex, T result)
			{
				failure = ex;
				value = std::move(result);
			});

		io_context.run();

		if (failure)
		{
			std::rethrow_exception(failure);
		}

		return std::move(*value);
	}

	std::string Param(const std::string& url, std::string_view name)
	{
		const boost::urls::url parsed{ url };
		const auto it = parsed.params().find(name);
		return (parsed.params().end() == it) ? std::string{} : std::string{ (*it).value };
	}

	std::string FormField(const std::string& form, std::string_view name)
	{
		return Param("https://x/?" + form, name);
	}

	// An OidcClient talking to the mock provider without a network.
	struct OidcFixture
	{
		OidcFixture()
		{
			Discovery = Idp.DiscoveryDocument();
			Tokens = [this]() { return nlohmann::json{ { "access_token", "at-1" }, { "id_token", IdToken() } }; };

			Settings.Issuer = Idp.GetConfig().Issuer;
			Settings.ClientId = Idp.GetConfig().Audience;
			Settings.RedirectUri = "https://pool.example.com/";
			Settings.Groups.Map = { { "pool-admins", "Administrators" } };
			Settings.Now = [this]() { return Now; };
		}

		std::string IdToken(nlohmann::json extra = {}, Test::MockOidcProvider::TokenOptions options = {}) const
		{
			nlohmann::json claims{ { "nonce", Nonce }, { "preferred_username", "olga" } };
			claims.update(extra.is_null() ? nlohmann::json::object() : extra);
			return Idp.IssueIdToken("sub-1", { "family", "pool-admins" }, {}, claims, 5min, options);
		}

		Auth::OidcClient& Client()
		{
			if (nullptr == m_Client)
			{
				m_Client = std::make_unique<Auth::OidcClient>(Settings, [this](FetchRequest request) -> boost::asio::awaitable<FetchResponse>
					{
						Requests.push_back(request);

						nlohmann::json body;

						if (request.Url.ends_with("/.well-known/openid-configuration")) { body = Discovery; }
						else if (request.Url.ends_with("/token")) { body = Tokens(); }
						else if (request.Url.ends_with("/jwks")) { body = Idp.Jwks(); }
						else if (request.Url.ends_with("/userinfo")) { body = Userinfo; }

						co_return FetchResponse{ .Status = body.contains("error") ? 400u : 200u, .Body = body.dump() };
					});
			}

			return *m_Client;
		}

		Auth::OidcClient::StartResult Start()
		{
			auto started = RunToEnd(Client().Start());
			BOOST_REQUIRE_MESSAGE(started.Error.empty(), started.Error);
			Nonce = Param(started.AuthorizationUrl, "nonce");
			return started;
		}

		Auth::OidcClient::FinishResult SignIn()
		{
			const auto started = Start();
			return RunToEnd(Client().Finish("code-1", started.State));
		}

		const FetchRequest& TokenRequest() const
		{
			for (const auto& request : Requests)
			{
				if (request.Url.ends_with("/token"))
				{
					return request;
				}
			}

			throw std::runtime_error("no token request was sent");
		}

		Test::MockOidcProvider Idp;
		Auth::OidcClient::Config Settings;
		std::chrono::system_clock::time_point Now{ std::chrono::system_clock::now() };
		std::string Nonce;

		nlohmann::json Discovery;
		nlohmann::json Userinfo;
		std::function<nlohmann::json()> Tokens;
		std::vector<FetchRequest> Requests;

	private:
		std::unique_ptr<Auth::OidcClient> m_Client;
	};
}

BOOST_AUTO_TEST_SUITE(TestSuite_Oidc)

//-----------------------------------------------------------------------------
// THE SIGN-IN FLOW
//-----------------------------------------------------------------------------

BOOST_FIXTURE_TEST_CASE(Test_Oidc_SignIn, OidcFixture)
{
	Settings.ClientSecret = "s3cret:/";
	const auto started = Start();

	BOOST_CHECK(started.AuthorizationUrl.starts_with("https://mock-idp.test/authorize?"));
	BOOST_CHECK_EQUAL(Param(started.AuthorizationUrl, "response_type"), "code");
	BOOST_CHECK_EQUAL(Param(started.AuthorizationUrl, "client_id"), "aqualink-automate");
	BOOST_CHECK_EQUAL(Param(started.AuthorizationUrl, "redirect_uri"), "https://pool.example.com/");
	BOOST_CHECK_EQUAL(Param(started.AuthorizationUrl, "scope"), "openid profile");
	BOOST_CHECK_EQUAL(Param(started.AuthorizationUrl, "state"), started.State);
	BOOST_CHECK_EQUAL(Param(started.AuthorizationUrl, "code_challenge_method"), "S256");

	const auto finished = RunToEnd(Client().Finish("code-1", started.State));
	BOOST_REQUIRE_MESSAGE(finished.Profile.has_value(), finished.Error);
	BOOST_CHECK(Auth::SubjectProvider::Oidc == finished.Profile->Identity.Provider);
	BOOST_CHECK_EQUAL(finished.Profile->Identity.Issuer, "https://mock-idp.test");
	BOOST_CHECK_EQUAL(finished.Profile->Identity.Subject, "sub-1");
	BOOST_CHECK_EQUAL(finished.Profile->Username, "olga");
	BOOST_REQUIRE_EQUAL(finished.Profile->Groups.size(), 1u);
	BOOST_CHECK_EQUAL(finished.Profile->Groups[0], "Administrators");

	const auto& token_request = TokenRequest();
	BOOST_CHECK_EQUAL(FormField(token_request.FormBody, "grant_type"), "authorization_code");
	BOOST_CHECK_EQUAL(FormField(token_request.FormBody, "code"), "code-1");
	BOOST_CHECK_EQUAL(FormField(token_request.FormBody, "redirect_uri"), "https://pool.example.com/");

	// PKCE: the verifier sent now is the one the challenge was made from.
	const auto verifier = FormField(token_request.FormBody, "code_verifier");
	std::string digest(SHA256_DIGEST_LENGTH, '\0');
	SHA256(reinterpret_cast<const unsigned char*>(verifier.data()), verifier.size(), reinterpret_cast<unsigned char*>(digest.data()));
	BOOST_CHECK_GE(verifier.size(), 43u);
	BOOST_CHECK_EQUAL(jwt::base::trim<jwt::alphabet::base64url>(jwt::base::encode<jwt::alphabet::base64url>(digest)), Param(started.AuthorizationUrl, "code_challenge"));

	// The secret travels in the header, form-encoded first, not in the body.
	BOOST_REQUIRE_EQUAL(token_request.Headers.size(), 1u);
	BOOST_CHECK_EQUAL(token_request.Headers[0].second, "Basic " + jwt::base::encode<jwt::alphabet::base64>("aqualink-automate:s3cret%3A%2F"));
	BOOST_CHECK(!token_request.FormBody.contains("s3cret"));
}

BOOST_FIXTURE_TEST_CASE(Test_Oidc_PublicClientSendsItsIdInTheBody, OidcFixture)
{
	BOOST_REQUIRE(SignIn().Profile.has_value());
	BOOST_CHECK(TokenRequest().Headers.empty());
	BOOST_CHECK_EQUAL(FormField(TokenRequest().FormBody, "client_id"), "aqualink-automate");
}

BOOST_FIXTURE_TEST_CASE(Test_Oidc_SecretInTheBodyWhenTheProviderWantsIt, OidcFixture)
{
	Settings.ClientSecret = "s3cret";
	Discovery["token_endpoint_auth_methods_supported"] = { "client_secret_post" };

	BOOST_REQUIRE(SignIn().Profile.has_value());
	BOOST_CHECK(TokenRequest().Headers.empty());
	BOOST_CHECK_EQUAL(FormField(TokenRequest().FormBody, "client_secret"), "s3cret");
}

BOOST_FIXTURE_TEST_CASE(Test_Oidc_StateWorksOnceAndExpires, OidcFixture)
{
	BOOST_CHECK(!RunToEnd(Client().Finish("code-1", "never-issued")).Profile.has_value());

	const auto used = Start();
	BOOST_REQUIRE(RunToEnd(Client().Finish("code-1", used.State)).Profile.has_value());
	BOOST_CHECK(!RunToEnd(Client().Finish("code-1", used.State)).Profile.has_value());

	const auto late = Start();
	Now += 11min;
	BOOST_CHECK(!RunToEnd(Client().Finish("code-1", late.State)).Profile.has_value());
}

BOOST_FIXTURE_TEST_CASE(Test_Oidc_AbandonedSignInsAreBounded, OidcFixture)
{
	const auto first = Start();

	for (int i = 0; i < 256; ++i)
	{
		Now += 1ms;
		std::ignore = Start();
	}

	const auto last = Start();
	BOOST_CHECK(!RunToEnd(Client().Finish("code-1", first.State)).Profile.has_value());
	BOOST_CHECK(RunToEnd(Client().Finish("code-1", last.State)).Profile.has_value());
}

BOOST_FIXTURE_TEST_CASE(Test_Oidc_UserinfoFillsInWhatTheTokenLeavesOut, OidcFixture)
{
	Settings.UsernameClaim = "nickname";
	Discovery["userinfo_endpoint"] = "https://mock-idp.test/userinfo";
	Userinfo = { { "sub", "sub-1" }, { "nickname", "Ollie" }, { "groups", { "nobody" } } };

	auto finished = SignIn();
	BOOST_REQUIRE_MESSAGE(finished.Profile.has_value(), finished.Error);
	BOOST_CHECK_EQUAL(finished.Profile->Username, "Ollie");
	BOOST_CHECK_EQUAL(finished.Profile->Groups.size(), 1u);    // The signed token wins.
	BOOST_CHECK_EQUAL(Requests.back().Headers[0].second, "Bearer at-1");

	Userinfo["sub"] = "sub-2";
	BOOST_CHECK(!SignIn().Profile.has_value());
}

BOOST_FIXTURE_TEST_CASE(Test_Oidc_UsernameFallsBack, OidcFixture)
{
	Settings.UsernameClaim = "nickname";
	BOOST_CHECK_EQUAL(SignIn().Profile->Username, "sub-1");

	Tokens = [this]() { return nlohmann::json{ { "id_token", IdToken({ { "email", "olga@example.org" } }) } }; };
	BOOST_CHECK_EQUAL(SignIn().Profile->Username, "olga@example.org");
}

BOOST_FIXTURE_TEST_CASE(Test_Oidc_BadDiscoveryDocumentRefused, OidcFixture)
{
	Discovery["issuer"] = "https://someone-else.test";
	BOOST_CHECK(!RunToEnd(Client().Start()).Error.empty());

	Discovery["issuer"] = "https://mock-idp.test";
	Discovery["token_endpoint"] = "http://mock-idp.test/token";
	BOOST_CHECK(!RunToEnd(Client().Start()).Error.empty());

	// A failure is not remembered.
	Discovery = Idp.DiscoveryDocument();
	BOOST_CHECK(RunToEnd(Client().Start()).Error.empty());
}

BOOST_FIXTURE_TEST_CASE(Test_Oidc_ProviderErrorIsReported, OidcFixture)
{
	Tokens = []() { return nlohmann::json{ { "error", "invalid_client" } }; };
	BOOST_CHECK(SignIn().Error.contains("invalid_client"));
}

//-----------------------------------------------------------------------------
// ID TOKEN VALIDATION
//-----------------------------------------------------------------------------

BOOST_FIXTURE_TEST_CASE(Test_Oidc_UntrustworthyIdTokensRefused, OidcFixture)
{
	Nonce = "n-1";

	const Auth::IdTokenExpectations expected{ .Issuer = "https://mock-idp.test", .ClientId = "aqualink-automate", .Nonce = "n-1" };

	const auto error_for = [&](const std::string& token, const Auth::IdTokenExpectations& expectations)
	{
		std::string error;
		BOOST_CHECK(!Auth::VerifyIdToken(token, Idp.Jwks(), expectations, error).has_value());
		return error;
	};

	std::string error;
	BOOST_REQUIRE_MESSAGE(Auth::VerifyIdToken(IdToken(), Idp.Jwks(), expected, error).has_value(), error);
	BOOST_REQUIRE_MESSAGE(Auth::VerifyIdToken(IdToken({ { "azp", "aqualink-automate" }, { "aud", { "aqualink-automate", "other" } } }), Idp.Jwks(), expected, error).has_value(), error);

	BOOST_CHECK(!error_for(IdToken({}, { .UseWrongKey = true }), expected).empty());
	BOOST_CHECK(!error_for(IdToken({}, { .Expired = true }), expected).empty());
	BOOST_CHECK(!error_for("not-a-token", expected).empty());
	BOOST_CHECK(!error_for("", expected).empty());

	BOOST_CHECK(error_for(IdToken({ { "nonce", "n-2" } }), expected).contains("nonce"));
	BOOST_CHECK(error_for(IdToken({ { "azp", "other" } }), expected).contains("another client"));
	BOOST_CHECK(error_for(IdToken({ { "aud", { "aqualink-automate", "other" } } }), expected).contains("another client"));

	auto other_issuer = expected;
	other_issuer.Issuer = "https://someone-else.test";
	BOOST_CHECK(!error_for(IdToken(), other_issuer).empty());

	auto other_client = expected;
	other_client.ClientId = "other";
	BOOST_CHECK(!error_for(IdToken(), other_client).empty());

	auto no_nonce = expected;
	no_nonce.Nonce.clear();
	BOOST_CHECK(!error_for(IdToken({ { "nonce", "" } }), no_nonce).empty());
}

BOOST_FIXTURE_TEST_CASE(Test_Oidc_AlgorithmConfusionRefused, OidcFixture)
{
	const Auth::IdTokenExpectations expected{ .Issuer = "https://mock-idp.test", .ClientId = "aqualink-automate", .Nonce = "n-1" };

	const auto builder = [this]()
	{
		return jwt::create<JwtTraits>()
			.set_key_id(Idp.Kid())
			.set_issuer("https://mock-idp.test")
			.set_audience("aqualink-automate")
			.set_subject("sub-1")
			.set_expires_at(std::chrono::system_clock::now() + 5min)
			.set_payload_claim("nonce", jwt::basic_claim<JwtTraits>(nlohmann::json("n-1")));
	};

	std::string error;

	// The public key is public: it must never work as an HMAC secret.
	BOOST_CHECK(!Auth::VerifyIdToken(builder().sign(jwt::algorithm::hs256{ Idp.PublicKeyPem() }), Idp.Jwks(), expected, error).has_value());
	BOOST_CHECK(error.contains("HS256"));

	BOOST_CHECK(!Auth::VerifyIdToken(builder().sign(jwt::algorithm::none{}), Idp.Jwks(), expected, error).has_value());
	BOOST_CHECK(error.contains("none"));
}

BOOST_AUTO_TEST_CASE(Test_Oidc_EllipticCurveTokenAccepted)
{
	const std::unique_ptr<EVP_PKEY, decltype(&EVP_PKEY_free)> key(EVP_EC_gen("P-256"), &EVP_PKEY_free);
	BOOST_REQUIRE(nullptr != key);

	const auto pem = [&key](bool private_part)
	{
		const std::unique_ptr<BIO, decltype(&BIO_free_all)> bio(BIO_new(BIO_s_mem()), &BIO_free_all);

		if (private_part)
		{
			PEM_write_bio_PrivateKey(bio.get(), key.get(), nullptr, nullptr, 0, nullptr, nullptr);
		}
		else
		{
			PEM_write_bio_PUBKEY(bio.get(), key.get());
		}

		char* data{ nullptr };
		const auto size = BIO_get_mem_data(bio.get(), &data);
		return std::string{ data, static_cast<std::size_t>(size) };
	};

	const auto coordinate = [&key](const char* name)
	{
		BIGNUM* raw{ nullptr };
		BOOST_REQUIRE_EQUAL(EVP_PKEY_get_bn_param(key.get(), name, &raw), 1);
		const std::unique_ptr<BIGNUM, decltype(&BN_free)> number(raw, &BN_free);
		std::string bytes(32, '\0');
		BN_bn2binpad(number.get(), reinterpret_cast<unsigned char*>(bytes.data()), static_cast<int>(bytes.size()));
		return jwt::base::trim<jwt::alphabet::base64url>(jwt::base::encode<jwt::alphabet::base64url>(bytes));
	};

	nlohmann::json jwks;
	jwks["keys"] = nlohmann::json::array({ { { "kty", "EC" }, { "crv", "P-256" }, { "x", coordinate(OSSL_PKEY_PARAM_EC_PUB_X) }, { "y", coordinate(OSSL_PKEY_PARAM_EC_PUB_Y) } } });

	const auto token = jwt::create<JwtTraits>()
		.set_issuer("https://idp")
		.set_audience("me")
		.set_subject("sub-1")
		.set_expires_at(std::chrono::system_clock::now() + 5min)
		.set_payload_claim("nonce", jwt::basic_claim<JwtTraits>(nlohmann::json("n-1")))
		.sign(jwt::algorithm::es256{ pem(false), pem(true) });

	std::string error;
	BOOST_CHECK_MESSAGE(Auth::VerifyIdToken(token, jwks, { .Issuer = "https://idp", .ClientId = "me", .Nonce = "n-1" }, error).has_value(), error);
}

//-----------------------------------------------------------------------------
// THE HTTP FETCHER
//-----------------------------------------------------------------------------

BOOST_AUTO_TEST_CASE(Test_HttpFetch_ConfidentialUrls)
{
	for (const auto* url : { "https://idp.example.com/x", "http://localhost:9000/x", "http://127.0.0.1/x", "http://[::1]:9000/x" })
	{
		BOOST_CHECK_MESSAGE(HTTP::Client::IsConfidentialUrl(url), url);
	}

	for (const auto* url : { "", "http://idp.example.com/x", "http://localhost.example.com/", "http://localhost@evil.example.com/", "ftp://localhost/x", "/x", "https:///x" })
	{
		BOOST_CHECK_MESSAGE(!HTTP::Client::IsConfidentialUrl(url), url);
	}

	BOOST_CHECK_THROW(std::ignore = RunToEnd(HTTP::Client::MakeFetch("")({ .Url = "http://idp.example.com/" })), std::runtime_error);
}

BOOST_AUTO_TEST_CASE(Test_HttpFetch_PostsAFormAndReadsTheAnswer)
{
	using boost::asio::ip::tcp;

	boost::asio::io_context server_context;
	tcp::acceptor acceptor(server_context, { boost::asio::ip::make_address("127.0.0.1"), 0 });
	std::string received;

	std::jthread server([&]()
		{
			auto socket = acceptor.accept();
			boost::asio::streambuf buffer;
			boost::asio::read_until(socket, buffer, "a=b");
			received.assign(std::istreambuf_iterator<char>(&buffer), {});
			boost::asio::write(socket, boost::asio::buffer(std::string{ "HTTP/1.1 400 Bad Request\r\nContent-Length: 2\r\n\r\n{}" }));
		});

	const auto url = "http://127.0.0.1:" + std::to_string(acceptor.local_endpoint().port()) + "/token?x=1";
	const auto response = RunToEnd(HTTP::Client::MakeFetch("")({ .Url = url, .FormBody = "a=b", .Headers = { { "Authorization", "Basic abc" } } }));
	server.join();

	BOOST_CHECK_EQUAL(response.Status, 400u);
	BOOST_CHECK_EQUAL(response.Body, "{}");
	BOOST_CHECK(received.starts_with("POST /token?x=1 HTTP/1.1\r\n"));
	BOOST_CHECK(received.contains("Authorization: Basic abc\r\n"));
	BOOST_CHECK(received.contains("application/x-www-form-urlencoded"));
}

BOOST_AUTO_TEST_SUITE_END()
