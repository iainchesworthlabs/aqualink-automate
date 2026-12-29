#include <boost/test/unit_test.hpp>

#include <cstdint>
#include <filesystem>
#include <format>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

#include <boost/asio/buffer.hpp>
#include <boost/beast/core/buffer_traits.hpp>
#include <boost/beast/core/buffers_range.hpp>
#include <boost/beast/http/field.hpp>
#include <boost/beast/http/parser.hpp>
#include <boost/beast/http/verb.hpp>
#include <nlohmann/json.hpp>

#include "auth/api_key_store.h"
#include "auth/audit_log.h"
#include "auth/entitlement.h"
#include "auth/group.h"
#include "auth/group_store.h"
#include "auth/panel_pairing.h"
#include "auth/subject.h"
#include "http/server/routing/routing.h"
#include "http/server/server_types.h"
#include "http/webroute_pairing.h"

using namespace AqualinkAutomate;

//=============================================================================
// The pairing of a wall panel through the routing layer: the panel asks and
// collects without a credential, and only an administrator can decide.
//=============================================================================

namespace
{
	namespace fs = std::filesystem;

	using Status = boost::beast::http::status;

	constexpr auto GET = boost::beast::http::verb::get;
	constexpr auto POST = boost::beast::http::verb::post;
	constexpr auto PUT = boost::beast::http::verb::put;

	constexpr std::string_view ADMIN_BEARER{ "admin-credential" };
	constexpr std::string_view VIEWER_BEARER{ "viewer-credential" };

	struct PairingFixture
	{
		PairingFixture()
		{
			static std::uint32_t counter{ 0 };
			Dir = fs::temp_directory_path() / std::format("aa-pairing-routes-{}", counter++);
			fs::create_directories(Dir);

			ApiKeys = std::make_shared<Auth::ApiKeyStore>(Auth::ApiKeyStore::Load(Dir / "api-keys.json"));
			Groups = std::make_unique<Auth::GroupStore>(Auth::GroupStore::Load(Dir / "groups.json"));
			Audit = std::make_unique<Auth::AuditLog>(Auth::AuditLog::Config{});

			HTTP::Routing::Clear();
			HTTP::Routing::Add(std::make_unique<HTTP::WebRoute_AuthPairing>(Pairing));
			HTTP::Routing::Add(std::make_unique<HTTP::WebRoute_AuthPairingClaim>(Pairing, *ApiKeys, *Audit));
			HTTP::Routing::Add(std::make_unique<HTTP::WebRoute_Pairing>(Pairing, *Groups, *Audit));

			HTTP::Routing::SecurityConfig security;
			security.AuthModeEnabled = true;
			HTTP::Routing::SetSecurityConfig(std::move(security));

			// Stub resolver: the bearer string selects the subject shape.
			HTTP::Routing::SetSubjectResolver([](const HTTP::Request& req, bool) -> Auth::Subject
				{
					const auto it = req.find(boost::beast::http::field::authorization);
					const std::string header = (req.end() != it) ? std::string{ it->value() } : std::string{};

					if (header == std::format("Bearer {}", ADMIN_BEARER))
					{
						Auth::Subject admin;
						admin.Id = "admin-1";
						admin.Username = "admin";
						admin.Authenticated = true;
						admin.Provider = Auth::SubjectProvider::Local;
						admin.Entitlements = Auth::EntitlementSet::Parse({ "system.admin" });
						return admin;
					}

					if (header == std::format("Bearer {}", VIEWER_BEARER))
					{
						Auth::Subject viewer;
						viewer.Id = "viewer-1";
						viewer.Username = "viewer";
						viewer.Authenticated = true;
						viewer.Provider = Auth::SubjectProvider::Local;
						viewer.Entitlements = Auth::EntitlementSet::Parse({ "equipment.view" });
						return viewer;
					}

					return Auth::Subject::Anonymous();
				});
		}

		~PairingFixture()
		{
			HTTP::Routing::Clear();

			std::error_code ec;
			fs::remove_all(Dir, ec);
		}

		HTTP::Request MakeRequest(boost::beast::http::verb method, std::string_view target, std::string_view raw_body = {}, std::string_view bearer = ADMIN_BEARER)
		{
			HTTP::Request req;
			req.version(11);
			req.method(method);
			req.target(target);
			req.set(boost::beast::http::field::host, "localhost.localdomain");

			if (!bearer.empty())
			{
				req.set(boost::beast::http::field::authorization, "Bearer " + std::string{ bearer });
			}

			if (!raw_body.empty())
			{
				req.set(boost::beast::http::field::content_type, "application/json");
				req.body() = std::string{ raw_body };
				req.prepare_payload();
			}

			return req;
		}

		HTTP::Request MakeJsonRequest(boost::beast::http::verb method, std::string_view target, const nlohmann::json& body, std::string_view bearer = ADMIN_BEARER)
		{
			return MakeRequest(method, target, body.dump(), bearer);
		}

		// Route through the synchronous facade and render the type-erased
		// message_generator back into an inspectable Response.
		HTTP::Response Dispatch(const HTTP::Request& req)
		{
			auto msg = HTTP::Routing::HTTP_OnRequest(req, "192.168.1.50");

			boost::beast::error_code ec;
			std::string wire;

			while (!msg.is_done())
			{
				const auto buffers = msg.prepare(ec);
				BOOST_REQUIRE(!ec);

				for (const auto b : boost::beast::buffers_range_ref(buffers))
				{
					wire.append(static_cast<const char*>(b.data()), b.size());
				}

				msg.consume(boost::beast::buffer_bytes(buffers));
			}

			boost::beast::http::response_parser<boost::beast::http::string_body> parser;
			parser.eager(true);
			parser.put(boost::asio::buffer(wire), ec);
			BOOST_REQUIRE_MESSAGE(!ec, "Could not parse serialised response: " + ec.message());

			if (!parser.is_done())
			{
				parser.put_eof(ec);
				BOOST_REQUIRE_MESSAGE(!ec, "Could not finish parsing serialised response: " + ec.message());
			}

			return parser.release();
		}

		nlohmann::json BodyOf(const HTTP::Response& resp)
		{
			return nlohmann::json::parse(resp.body(), nullptr, false);
		}

		// The request that a panel makes: the id that only it knows, and the code on its screen.
		nlohmann::json StartPanel()
		{
			const auto resp = Dispatch(MakeRequest(POST, "/api/auth/pairing", {}, {}));
			BOOST_REQUIRE(Status::created == resp.result());
			return BodyOf(resp);
		}

		HTTP::Response Claim(const nlohmann::json& started)
		{
			return Dispatch(MakeJsonRequest(POST, "/api/auth/pairing/claim", { { "request_id", started["request_id"] } }, {}));
		}

		HTTP::Response Approve(const nlohmann::json& started, std::string_view group = "Wall panels", std::string_view bearer = ADMIN_BEARER)
		{
			return Dispatch(MakeJsonRequest(POST, "/api/pairing", { { "code", started["code"] }, { "approve", true }, { "label", "Gym panel" }, { "target_group", group } }, bearer));
		}

		fs::path Dir;
		Auth::PanelPairing Pairing{ Auth::PanelPairing::Config{} };
		std::shared_ptr<Auth::ApiKeyStore> ApiKeys;
		std::unique_ptr<Auth::GroupStore> Groups;
		std::unique_ptr<Auth::AuditLog> Audit;
	};
}

BOOST_AUTO_TEST_SUITE(TestSuite_HttpPairing)

BOOST_FIXTURE_TEST_CASE(Test_Pairing_ApprovedPanelGetsAWorkingKey, PairingFixture)
{
	const auto started = StartPanel();
	BOOST_CHECK_EQUAL(started.value("expires_in", 0), 600);
	BOOST_CHECK_EQUAL(BodyOf(Claim(started)).value("status", ""), "pending");

	const auto requests = BodyOf(Dispatch(MakeRequest(GET, "/api/pairing")))["requests"];
	BOOST_REQUIRE_EQUAL(requests.size(), 1);
	BOOST_CHECK_EQUAL(requests[0].value("code", ""), started.value("code", "?"));
	BOOST_CHECK_EQUAL(requests[0].value("peer_ip", ""), "192.168.1.50");
	BOOST_CHECK(!requests[0].contains("request_id"));

	const auto approved = Approve(started);
	BOOST_CHECK(Status::ok == approved.result());
	BOOST_CHECK(BodyOf(approved).value("approved", false));
	BOOST_CHECK(ApiKeys->All().empty());

	const auto claimed = BodyOf(Claim(started));
	BOOST_CHECK_EQUAL(claimed.value("status", ""), "approved");

	const auto key = ApiKeys->Authenticate(claimed.value("token", ""), 0);
	BOOST_REQUIRE(key.has_value());
	BOOST_CHECK_EQUAL(key->Label, "Gym panel");
	BOOST_CHECK_EQUAL(key->Group, "Wall panels");
	BOOST_CHECK(key->Entitlements.Empty());

	BOOST_CHECK(Status::not_found == Claim(started).result());
	BOOST_CHECK_EQUAL(ApiKeys->All().size(), 1);
}

BOOST_FIXTURE_TEST_CASE(Test_Pairing_OnlyAnAdministratorDecides, PairingFixture)
{
	const auto started = StartPanel();

	BOOST_CHECK(Status::unauthorized == Dispatch(MakeRequest(GET, "/api/pairing", {}, {})).result());
	BOOST_CHECK(Status::forbidden == Dispatch(MakeRequest(GET, "/api/pairing", {}, VIEWER_BEARER)).result());
	BOOST_CHECK(Status::unauthorized == Approve(started, "Wall panels", {}).result());
	BOOST_CHECK(Status::forbidden == Approve(started, "Wall panels", VIEWER_BEARER).result());

	BOOST_CHECK_EQUAL(BodyOf(Claim(started)).value("status", ""), "pending");
}

BOOST_FIXTURE_TEST_CASE(Test_Pairing_RefusedPanelGetsNothing, PairingFixture)
{
	const auto started = StartPanel();
	const nlohmann::json refusal{ { "code", started["code"] }, { "approve", false } };

	const auto refused = Dispatch(MakeJsonRequest(POST, "/api/pairing", refusal));
	BOOST_CHECK(Status::ok == refused.result());
	BOOST_CHECK(!BodyOf(refused).value("approved", true));

	BOOST_CHECK(Status::not_found == Claim(started).result());
	BOOST_CHECK(Status::not_found == Dispatch(MakeJsonRequest(POST, "/api/pairing", refusal)).result());
	BOOST_CHECK(ApiKeys->All().empty());
}

BOOST_FIXTURE_TEST_CASE(Test_Pairing_BadDecisionsAreRejected, PairingFixture)
{
	const auto started = StartPanel();
	const auto code = started["code"];

	for (const auto& body : {
		nlohmann::json{ { "approve", true } },
		nlohmann::json{ { "code", code } },
		nlohmann::json{ { "code", code }, { "approve", "yes" } },
		nlohmann::json{ { "code", code }, { "approve", true }, { "target_group", "Wall panels" } },
		nlohmann::json{ { "code", code }, { "approve", true }, { "label", "x" } },
		nlohmann::json("text") })
	{
		BOOST_TEST_CONTEXT(body.dump())
		{
			BOOST_CHECK(Status::bad_request == Dispatch(MakeJsonRequest(POST, "/api/pairing", body)).result());
		}
	}
	BOOST_CHECK(Status::bad_request == Dispatch(MakeRequest(POST, "/api/pairing", "not json")).result());

	// A panel on a wall never gets administrator rights, and is of no use if it can show nothing.
	std::string error;
	BOOST_REQUIRE(Groups->Upsert({ .Name = "Mixed", .Entitlements = Auth::EntitlementSet::Parse({ "equipment.view", "system.admin" }) }, error));

	for (const auto& [group, expected] : { std::pair{ "Administrators", "group_not_suitable" }, std::pair{ "Mixed", "group_not_suitable" }, std::pair{ "Guest", "group_not_suitable" }, std::pair{ "No such group", "unknown_group" } })
	{
		BOOST_TEST_CONTEXT(group)
		{
			const auto resp = Approve(started, group);
			BOOST_CHECK(Status::bad_request == resp.result());
			BOOST_CHECK(resp.body().contains(expected));
		}
	}

	BOOST_CHECK_EQUAL(BodyOf(Claim(started)).value("status", ""), "pending");
}

BOOST_FIXTURE_TEST_CASE(Test_Pairing_UnknownClaimAndMethods, PairingFixture)
{
	BOOST_CHECK(Status::not_found == Dispatch(MakeRequest(POST, "/api/auth/pairing/claim", "not json", {})).result());
	BOOST_CHECK(Status::not_found == Dispatch(MakeJsonRequest(POST, "/api/auth/pairing/claim", { { "request_id", "unknown" } }, {})).result());

	BOOST_CHECK(Status::method_not_allowed == Dispatch(MakeRequest(GET, "/api/auth/pairing", {}, {})).result());
	BOOST_CHECK(Status::method_not_allowed == Dispatch(MakeRequest(GET, "/api/auth/pairing/claim", {}, {})).result());
	BOOST_CHECK(Status::method_not_allowed == Dispatch(MakeRequest(PUT, "/api/pairing")).result());
}

BOOST_FIXTURE_TEST_CASE(Test_Pairing_TooManyWaitingPanels, PairingFixture)
{
	for (int panel = 0; panel < 8; ++panel)
	{
		BOOST_REQUIRE(Pairing.Start(std::format("192.168.1.{}", panel)).has_value());
	}
	BOOST_CHECK(Status::too_many_requests == Dispatch(MakeRequest(POST, "/api/auth/pairing", {}, {})).result());
}

BOOST_AUTO_TEST_SUITE_END()
