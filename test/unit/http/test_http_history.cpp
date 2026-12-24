#include <memory>
#include <string>

#include <boost/asio/io_context.hpp>
#include <boost/beast/http/verb.hpp>
#include <boost/test/unit_test.hpp>
#include <nlohmann/json.hpp>

#include "history/history_service.h"
#include "http/server/server_types.h"
#include "http/webroute_history.h"
#include "http/webroute_history_export.h"
#include "options/options_history_options.h"

#include "support/unit_test_hublocatorinjector.h"

using namespace AqualinkAutomate;

namespace
{
	HTTP::Request MakeRequest(const std::string& target, boost::beast::http::verb verb = boost::beast::http::verb::get)
	{
		HTTP::Request req;
		req.method(verb);
		req.target(target);
		req.version(11);
		return req;
	}

	// One reading at 1700000000 (2023-11-14 22:13:20 UTC) and a device that is on for 60 s.
	struct HistoryRouteFixture : public Test::HubLocatorInjector
	{
		HistoryRouteFixture()
		{
			Options::History::HistorySettings settings;
			settings.db_path = ":memory:";
			history = std::make_shared<History::HistoryService>(io, *this, settings);
			history->SetClock([this] { return now; });
			history->Start();

			history->RecordNumeric("temp/pool", "C", 28.5);
			history->RecordDeviceState("device/pump", "=Pump \"A\"", 1.0);
			now += 60;
			history->RecordDeviceState("device/pump", "=Pump \"A\"", 0.0);
		}

		boost::asio::io_context io;
		std::int64_t now{ 1'700'000'000 };
		std::shared_ptr<History::HistoryService> history;
	};
}

BOOST_FIXTURE_TEST_SUITE(TestSuite_HttpHistory, HistoryRouteFixture)

BOOST_AUTO_TEST_CASE(Series_ReadingHasASummary_StateHasItsTimeOn)
{
	HTTP::WebRoute_History route(history);

	auto body = nlohmann::json::parse(route.OnRequest(MakeRequest("/api/history/series?key=temp/pool")).body());
	BOOST_CHECK_EQUAL(body.at("points").size(), 1u);
	BOOST_CHECK_EQUAL(body.at("summary").at("max").get<double>(), 28.5);
	BOOST_CHECK(!body.contains("on_seconds"));

	body = nlohmann::json::parse(route.OnRequest(MakeRequest("/api/history/series?key=device/pump")).body());
	BOOST_CHECK_EQUAL(body.at("points").size(), 2u);
	BOOST_CHECK(body.at("initial").is_null());
	BOOST_CHECK_EQUAL(body.at("on_seconds").get<int>(), 60);
	BOOST_CHECK(!body.contains("summary"));
}

BOOST_AUTO_TEST_CASE(Series_ListGivesTheLastValue)
{
	HTTP::WebRoute_History route(history);
	const auto body = nlohmann::json::parse(route.OnRequest(MakeRequest("/api/history/series")).body());
	BOOST_REQUIRE_EQUAL(body.size(), 2u);
	BOOST_CHECK_EQUAL(body[0].at("key").get<std::string>(), "device/pump");
	BOOST_CHECK_EQUAL(body[0].at("last_value").get<double>(), 0.0);
	BOOST_CHECK_EQUAL(body[1].at("last_value").get<double>(), 28.5);
}

BOOST_AUTO_TEST_CASE(Export_WritesTheSelectedSeriesAsCsv)
{
	HTTP::WebRoute_HistoryExport route(history);
	const auto resp = route.OnRequest(MakeRequest("/api/history/export?key=temp%2Fpool&key=device/pump"));
	BOOST_REQUIRE_EQUAL(boost::beast::http::status::ok, resp.result());
	BOOST_CHECK_EQUAL(std::string(resp[boost::beast::http::field::content_type]), "text/csv; charset=utf-8");

	// The label starts with "=", which a spreadsheet would run as a formula.
	BOOST_CHECK_EQUAL(resp.body(),
		"time_utc,series,name,value,unit\r\n"
		"2023-11-14 22:13:20,\"temp/pool\",\"\",28.5,\"C\"\r\n"
		"2023-11-14 22:13:20,\"device/pump\",\"'=Pump \"\"A\"\"\",1,\"state\"\r\n"
		"2023-11-14 22:14:20,\"device/pump\",\"'=Pump \"\"A\"\"\",0,\"state\"\r\n");
}

BOOST_AUTO_TEST_CASE(Export_HourlySummaries)
{
	now += 3600;
	HTTP::WebRoute_HistoryExport route(history);
	const auto resp = route.OnRequest(MakeRequest("/api/history/export?key=temp/pool&key=device/pump&resolution=hour"));
	BOOST_REQUIRE_EQUAL(boost::beast::http::status::ok, resp.result());
	BOOST_CHECK_EQUAL(resp.body(),
		"time_utc,series,name,min,max,avg,count,on_seconds,unit\r\n"
		"2023-11-14 22:00:00,\"temp/pool\",\"\",28.5,28.5,28.5000,1,,\"C\"\r\n"
		"2023-11-14 22:00:00,\"device/pump\",\"'=Pump \"\"A\"\"\",,,,2,60,\"state\"\r\n");
}

BOOST_AUTO_TEST_CASE(Export_Refusals)
{
	HTTP::WebRoute_HistoryExport route(history);
	const auto status = [&route](const std::string& query) { return route.OnRequest(MakeRequest("/api/history/export" + query)).result(); };
	BOOST_CHECK_EQUAL(boost::beast::http::status::bad_request, status(""));
	BOOST_CHECK_EQUAL(boost::beast::http::status::bad_request, status("?key=temp/pool&from=10&to=5"));
	BOOST_CHECK_EQUAL(boost::beast::http::status::bad_request, status("?key=temp/pool&resolution=day"));
	BOOST_CHECK_EQUAL(boost::beast::http::status::not_found, status("?key=temp/pool&key=nope"));
	BOOST_CHECK_EQUAL(boost::beast::http::status::method_not_allowed, route.OnRequest(MakeRequest("/api/history/export?key=temp/pool", boost::beast::http::verb::post)).result());

	HTTP::WebRoute_HistoryExport disabled(nullptr);
	BOOST_CHECK_EQUAL(boost::beast::http::status::service_unavailable, disabled.OnRequest(MakeRequest("/api/history/export?key=temp/pool")).result());

	HTTP::WebRoute_HistoryExport limited(history, 2);
	const auto resp = limited.OnRequest(MakeRequest("/api/history/export?key=temp/pool&key=device/pump"));
	BOOST_CHECK_EQUAL(boost::beast::http::status::payload_too_large, resp.result());
	BOOST_CHECK_EQUAL(nlohmann::json::parse(resp.body()).at("code").get<std::string>(), "export_too_large");
}

BOOST_AUTO_TEST_SUITE_END()
