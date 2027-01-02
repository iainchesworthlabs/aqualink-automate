#include <boost/test/unit_test.hpp>

#include <chrono>
#include <format>
#include <memory>
#include <optional>
#include <string>
#include <string_view>

#include <boost/beast/http/verb.hpp>
#include <nlohmann/json.hpp>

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
		std::shared_ptr<HTTP::WallPanels> Panels{ std::make_shared<HTTP::WallPanels>([this]() { return Now; }) };
		HTTP::WebRoute_WallPanels Admin{ Panels, nullptr };
		HTTP::WebRoute_WallPanelsReport Report{ Panels };
	};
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

	Now += 25h;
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
		{ "id", "short" }, { "version", "<b>1</b>" }, { "phase", "other" }, { "percent", 101 }, { "problem", "Not a key" }, { "handled", "x" } };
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

BOOST_AUTO_TEST_SUITE_END()
