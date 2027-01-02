#include <boost/test/unit_test.hpp>

#include <chrono>
#include <filesystem>
#include <format>
#include <fstream>
#include <memory>
#include <optional>
#include <string>
#include <string_view>

#include <boost/beast/http/verb.hpp>
#include <nlohmann/json.hpp>

#include "auth/subject.h"
#include "http/server/server_types.h"
#include "http/wall_panels.h"
#include "http/webroute_wall_panels.h"
#include "version/version.h"

using namespace AqualinkAutomate;
using namespace std::chrono_literals;

//=============================================================================
// A wall panel reports its version, and gets the request for an upgrade in the
// answer. The application never connects to a panel.
//=============================================================================

namespace
{
	using Status = boost::beast::http::status;

	constexpr auto GET = boost::beast::http::verb::get;
	constexpr auto POST = boost::beast::http::verb::post;
	constexpr auto PUT = boost::beast::http::verb::put;

	const std::string PANEL_ID(32, 'a');

	struct WallPanelsFixture
	{
		template<typename ROUTE>
		HTTP::Response Send(ROUTE& route, boost::beast::http::verb method, const nlohmann::json& body = {})
		{
			HTTP::Request req;
			req.version(11);
			req.method(method);
			req.target(route.Route());
			req.body() = body.dump();
			req.prepare_payload();
			return route.OnRequest(req);
		}

		static nlohmann::json ReportOf(std::string_view id = PANEL_ID)
		{
			return { { "id", id }, { "version", "0.1.0-rc.9" }, { "phase", "idle" }, { "percent", 0 }, { "problem", "" }, { "handled", "" } };
		}

		nlohmann::json SendReport(const nlohmann::json& report = ReportOf())
		{
			const auto resp = Send(Report, POST, report);
			BOOST_REQUIRE(Status::ok == resp.result());
			return nlohmann::json::parse(resp.body());
		}

		nlohmann::json ListedPanels()
		{
			const auto resp = Send(Admin, GET);
			BOOST_REQUIRE(Status::ok == resp.result());
			return nlohmann::json::parse(resp.body())["panels"];
		}

		HTTP::WallPanels::Clock::time_point Now{ HTTP::WallPanels::Clock::time_point{} + 1000h };
		std::shared_ptr<HTTP::WallPanels> Panels{ std::make_shared<HTTP::WallPanels>(std::filesystem::path{}, [this]() { return Now; }) };
		HTTP::WebRoute_WallPanels Admin{ Panels, nullptr };
		HTTP::WebRoute_WallPanelsReport Report{ Panels };
		std::string Revoked;
		HTTP::WebRoute_WallPanel One{ Panels, nullptr, [this](std::string_view key_id) { Revoked = key_id; return true; } };

		// The route of one panel has the id in its address.
		HTTP::Response SendToPanel(boost::beast::http::verb method, const nlohmann::json& body = {}, std::string_view id = PANEL_ID)
		{
			HTTP::Request req;
			req.version(11);
			req.method(method);
			req.target(std::format("/api/wall-panels/{}", id));
			req.body() = body.dump();
			req.prepare_payload();
			return One.OnRequest(req);
		}

		void Connect(std::string peer_ip, std::string key_id = {})
		{
			std::optional<HTTP::WallPanels::Request> waiting;
			BOOST_REQUIRE(Panels->Update({ .Id = PANEL_ID, .PeerIp = std::move(peer_ip), .KeyId = std::move(key_id), .Version = "0.1.0", .Phase = "idle" }, waiting));
		}
	};

	constexpr auto PATCH = boost::beast::http::verb::patch;
	constexpr auto DELETE_ = boost::beast::http::verb::delete_;

	Auth::Subject Key(std::string id)
	{
		Auth::Subject subject;
		subject.Id = std::move(id);
		subject.Provider = Auth::SubjectProvider::ApiKey;
		return subject;
	}
}

BOOST_FIXTURE_TEST_SUITE(TestSuite_HttpWallPanels, WallPanelsFixture)

BOOST_AUTO_TEST_CASE(Test_WallPanels_ListShowsWhatThePanelReported)
{
	BOOST_CHECK(ListedPanels().empty());

	auto report = ReportOf();
	report["phase"] = "loading";
	report["percent"] = 42;
	report["problem"] = "no_answer";
	BOOST_CHECK(SendReport(report)["upgrade"].is_null());

	Now += 30s;
	const auto panels = ListedPanels();
	BOOST_REQUIRE_EQUAL(panels.size(), 1U);
	BOOST_CHECK_EQUAL(panels[0]["version"], "0.1.0-rc.9");
	BOOST_CHECK_EQUAL(panels[0]["phase"], "loading");
	BOOST_CHECK_EQUAL(panels[0]["percent"], 42);
	BOOST_CHECK_EQUAL(panels[0]["problem"], "no_answer");
	BOOST_CHECK_EQUAL(panels[0]["seen_seconds_ago"], 30);
	BOOST_CHECK_EQUAL(panels[0]["online"], true);

	Now += 5min;
	BOOST_CHECK_EQUAL(ListedPanels()[0]["online"], false);

	Now += HTTP::WallPanels::FORGET;
	BOOST_CHECK(ListedPanels().empty());
}

BOOST_AUTO_TEST_CASE(Test_WallPanels_PanelGetsTheRequestUntilItSaysThatItHasIt)
{
	(void)SendReport();

	const auto asked = Send(Admin, POST, { { "id", PANEL_ID } });
	BOOST_REQUIRE(Status::accepted == asked.result());
	BOOST_CHECK_EQUAL(nlohmann::json::parse(asked.body())["version"], Version::VersionInfo::ProjectVersionFull());
	BOOST_CHECK_EQUAL(ListedPanels()[0]["upgrade_waits"], true);

	const auto upgrade = SendReport()["upgrade"];
	BOOST_REQUIRE(upgrade.is_object());
	BOOST_CHECK_EQUAL(upgrade["version"], Version::VersionInfo::ProjectVersionFull());
	BOOST_CHECK(SendReport()["upgrade"] == upgrade);

	auto report = ReportOf();
	report["handled"] = upgrade["request"];
	BOOST_CHECK(SendReport(report)["upgrade"].is_null());
	BOOST_CHECK_EQUAL(ListedPanels()[0]["upgrade_waits"], false);

	// The next request has a different number, so the panel does it again.
	BOOST_REQUIRE(Status::accepted == Send(Admin, POST, { { "id", PANEL_ID } }).result());
	const auto next = SendReport(report)["upgrade"];
	BOOST_REQUIRE(next.is_object());
	BOOST_CHECK(next["request"] != upgrade["request"]);
}

BOOST_AUTO_TEST_CASE(Test_WallPanels_RequestEndsWhenThePanelDoesNotAskInTime)
{
	(void)SendReport();
	BOOST_REQUIRE(Status::accepted == Send(Admin, POST, { { "id", PANEL_ID } }).result());

	Now += HTTP::WallPanels::REQUEST_LIFETIME;
	BOOST_CHECK(SendReport()["upgrade"].is_null());
}

BOOST_AUTO_TEST_CASE(Test_WallPanels_OnlyAPanelThatReportsCanBeAsked)
{
	BOOST_CHECK(Status::not_found == Send(Admin, POST, { { "id", PANEL_ID } }).result());
	BOOST_CHECK(Status::bad_request == Send(Admin, POST, { { "id", 1 } }).result());
	BOOST_CHECK(Status::method_not_allowed == Send(Admin, PUT).result());

	(void)SendReport();
	Now += HTTP::WallPanels::ONLINE + 1s;
	BOOST_CHECK(Status::conflict == Send(Admin, POST, { { "id", PANEL_ID } }).result());
}

BOOST_AUTO_TEST_CASE(Test_WallPanels_IncorrectReportIsRefused)
{
	BOOST_CHECK(Status::method_not_allowed == Send(Report, GET).result());
	BOOST_CHECK(Status::bad_request == Send(Report, POST, nlohmann::json::array()).result());

	// items() refers to this object, and not each compiler keeps a temporary object until the end of the loop.
	const nlohmann::json incorrect{
		{ "id", "short" }, { "version", "<b>1</b>" }, { "phase", "other" }, { "percent", 101 }, { "problem", "Not a key" }, { "handled", "x" }, { "kind", "other" } };
	for (const auto& [name, value] : incorrect.items())
	{
		auto report = ReportOf();
		report[name] = value;
		BOOST_CHECK_MESSAGE(Status::bad_request == Send(Report, POST, report).result(), name);
	}
	BOOST_CHECK(ListedPanels().empty());
}

BOOST_AUTO_TEST_CASE(Test_WallPanels_ListHasALimit)
{
	for (std::size_t number = 0; number < HTTP::WallPanels::MAX_PANELS; ++number)
	{
		(void)SendReport(ReportOf(std::format("{:032x}", number)));
	}
	BOOST_CHECK(Status::too_many_requests == Send(Report, POST, ReportOf()).result());

	// A panel that is in the list can always report.
	(void)SendReport(ReportOf(std::format("{:032x}", 0)));
}

BOOST_AUTO_TEST_CASE(Test_WallPanels_APersonCanNameLockAndRemoveAPanel)
{
	BOOST_CHECK(Status::not_found == SendToPanel(PATCH, { { "locked", true } }).result());

	Connect("192.0.2.10");
	BOOST_CHECK(Status::method_not_allowed == SendToPanel(GET).result());
	BOOST_CHECK(Status::bad_request == SendToPanel(PATCH, nlohmann::json::object()).result());
	BOOST_CHECK(Status::bad_request == SendToPanel(PATCH, { { "locked", "yes" } }).result());
	BOOST_CHECK(Status::bad_request == SendToPanel(PATCH, { { "name", std::string(HTTP::WallPanels::MAX_NAME + 1, 'x') } }).result());

	BOOST_CHECK(Status::no_content == SendToPanel(PATCH, { { "name", "Gym" }, { "locked", true } }).result());
	BOOST_CHECK_EQUAL(ListedPanels()[0]["name"], "Gym");
	BOOST_CHECK_EQUAL(ListedPanels()[0]["locked"], true);

	// It reports two times a minute, so it would come back.
	BOOST_CHECK(Status::conflict == SendToPanel(DELETE_).result());

	// A panel with a name or a lock stays in the list, also after a long time.
	Now += HTTP::WallPanels::FORGET + 24h;
	BOOST_CHECK_EQUAL(ListedPanels().size(), 1U);
	BOOST_CHECK(Status::no_content == SendToPanel(DELETE_).result());
	BOOST_CHECK(ListedPanels().empty());
}

BOOST_AUTO_TEST_CASE(Test_WallPanels_RemovalOfAnApprovedPanelRevokesItsKey)
{
	Connect("192.0.2.10", "key-1");
	BOOST_CHECK_EQUAL(ListedPanels()[0]["approved"], true);
	BOOST_CHECK(Status::no_content == SendToPanel(DELETE_).result());
	BOOST_CHECK_EQUAL(Revoked, "key-1");
}

BOOST_AUTO_TEST_CASE(Test_WallPanels_TheLockFollowsTheKeyOrTheAddress)
{
	const auto anonymous = Auth::Subject::Anonymous();

	Connect("192.0.2.10");
	BOOST_CHECK(!Panels->IsLocked(anonymous, "192.0.2.10"));
	BOOST_REQUIRE(Panels->Change(PANEL_ID, std::nullopt, true));
	BOOST_CHECK(Panels->IsLocked(anonymous, "192.0.2.10"));
	BOOST_CHECK(!Panels->IsLocked(anonymous, "192.0.2.11"));
	BOOST_CHECK(!Panels->IsLocked(anonymous, ""));

	// The panel gets a new address.
	Connect("192.0.2.11");
	BOOST_CHECK(Panels->IsLocked(anonymous, "192.0.2.11"));
	BOOST_CHECK(!Panels->IsLocked(anonymous, "192.0.2.10"));

	Connect("192.0.2.12", "key-1");
	BOOST_CHECK(Panels->IsLocked(Key("key-1"), "192.0.2.99"));
	BOOST_CHECK(!Panels->IsLocked(Key("key-2"), "192.0.2.12"));

	// A person who signs in at the panel.
	Auth::Subject person;
	person.Provider = Auth::SubjectProvider::Local;
	BOOST_CHECK(!Panels->IsLocked(person, "192.0.2.12"));
}

BOOST_AUTO_TEST_CASE(Test_WallPanels_ABrowserHasNoUpgrade)
{
	auto report = ReportOf();
	report["kind"] = "browser";
	(void)SendReport(report);
	BOOST_CHECK_EQUAL(ListedPanels()[0]["kind"], "browser");
	BOOST_CHECK(Status::conflict == Send(Admin, POST, { { "id", PANEL_ID } }).result());
}

BOOST_AUTO_TEST_CASE(Test_WallPanels_TheFileKeepsTheLockAfterARestart)
{
	const auto file = std::filesystem::temp_directory_path() / std::format("wall-panels-{}.json", std::chrono::steady_clock::now().time_since_epoch().count());
	const auto now = [this]() { return Now; };
	{
		HTTP::WallPanels panels{ file, now };
		std::optional<HTTP::WallPanels::Request> waiting;
		BOOST_REQUIRE(panels.Update({ .Id = PANEL_ID, .PeerIp = "192.0.2.10", .Version = "0.1.0", .Phase = "idle" }, waiting));
		BOOST_REQUIRE(panels.Change(PANEL_ID, "Gym", true));
	}
	{
		HTTP::WallPanels panels{ file, now };
		BOOST_REQUIRE_EQUAL(panels.List().size(), 1U);
		BOOST_CHECK_EQUAL(panels.List()[0].Name, "Gym");
		BOOST_CHECK(panels.List()[0].Seen == Now);
		BOOST_CHECK(panels.IsLocked(Auth::Subject::Anonymous(), "192.0.2.10"));
	}

	std::ofstream{ file } << "{";
	HTTP::WallPanels damaged{ file, now };
	BOOST_CHECK(damaged.List().empty());
	std::filesystem::remove(file);
}

BOOST_AUTO_TEST_SUITE_END()
