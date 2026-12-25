#include <chrono>
#include <memory>
#include <string>

#include <boost/asio/io_context.hpp>
#include <boost/beast/http/verb.hpp>
#include <boost/test/unit_test.hpp>
#include <nlohmann/json.hpp>

#include "alerting/webhook_sink.h"
#include "history/history_service.h"
#include "http/server/server_types.h"
#include "http/webroute_alerts.h"
#include "http/webroute_alerts_webhook.h"
#include "kernel/equipment_hub.h"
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

	struct AlertsRouteFixture : public Test::HubLocatorInjector
	{
		AlertsRouteFixture()
		{
			Options::History::HistorySettings settings;
			settings.db_path = ":memory:";
			history = std::make_shared<History::HistoryService>(io, *this, settings);
			history->Start();
		}

		boost::asio::io_context io;
		std::shared_ptr<History::HistoryService> history;
	};
}

BOOST_FIXTURE_TEST_SUITE(TestSuite_HttpAlerts, AlertsRouteFixture)

BOOST_AUTO_TEST_CASE(WithoutHistory_ActiveAlertsAreStillListed)
{
	Find<Kernel::EquipmentHub>()->PublishAlertTransition("salt_low", true, 1000, "Salt low", { { "salt_ppm", 2400 } });

	HTTP::WebRoute_Alerts route(*this, nullptr);
	const auto resp = route.OnRequest(MakeRequest("/api/alerts"));
	BOOST_REQUIRE_EQUAL(boost::beast::http::status::ok, resp.result());

	const auto body = nlohmann::json::parse(resp.body());
	BOOST_CHECK_EQUAL(body.at("history_enabled").get<bool>(), false);
	BOOST_CHECK(body.at("events").empty());
	BOOST_REQUIRE_EQUAL(body.at("active").size(), 1u);
	BOOST_CHECK_EQUAL(body["active"][0].at("condition").get<std::string>(), "salt_low");
	BOOST_CHECK_EQUAL(body["active"][0].at("ts").get<int>(), 1000);
	BOOST_CHECK_EQUAL(body["active"][0].at("params").at("salt_ppm").get<int>(), 2400);
}

BOOST_AUTO_TEST_CASE(WithHistory_EventsAreListedNewestFirst)
{
	history->RecordAlert("salt_low", true, 1000, "Salt low", nlohmann::json::object());
	history->RecordAlert("salt_low", false, 1600, "Salt ok", nlohmann::json::object());
	history->RecordAlert("service_mode", true, 2000, "Service", nlohmann::json::object());

	HTTP::WebRoute_Alerts route(*this, history);
	auto body = nlohmann::json::parse(route.OnRequest(MakeRequest("/api/alerts")).body());
	BOOST_CHECK_EQUAL(body.at("history_enabled").get<bool>(), true);
	BOOST_REQUIRE_EQUAL(body.at("events").size(), 2u);
	BOOST_CHECK_EQUAL(body["events"][0].at("state").get<std::string>(), "raised");
	BOOST_CHECK(body["events"][0].at("cleared_ts").is_null());
	BOOST_CHECK_EQUAL(body["events"][1].at("state").get<std::string>(), "cleared");
	BOOST_CHECK_EQUAL(body["events"][1].at("cleared_ts").get<int>(), 1600);

	body = nlohmann::json::parse(route.OnRequest(MakeRequest("/api/alerts?limit=1")).body());
	BOOST_REQUIRE_EQUAL(body.at("events").size(), 1u);
	BOOST_CHECK_EQUAL(body["events"][0].at("raised_ts").get<int>(), 2000);

	body = nlohmann::json::parse(route.OnRequest(MakeRequest("/api/alerts?before=2000")).body());
	BOOST_REQUIRE_EQUAL(body.at("events").size(), 1u);
	BOOST_CHECK_EQUAL(body["events"][0].at("raised_ts").get<int>(), 1000);
}

BOOST_AUTO_TEST_CASE(NonGet_Returns405)
{
	HTTP::WebRoute_Alerts route(*this, history);
	const auto resp = route.OnRequest(MakeRequest("/api/alerts", boost::beast::http::verb::post));
	BOOST_CHECK_EQUAL(boost::beast::http::status::method_not_allowed, resp.result());
}

BOOST_AUTO_TEST_CASE(Webhook_TestWithoutUrl_Returns409)
{
	auto sink = std::make_shared<Alerting::WebhookSink>(io, [] { return Alerting::WebhookConfig{}; });
	HTTP::WebRoute_AlertsWebhook route(sink);

	auto resp = route.OnRequest(MakeRequest("/api/alerts/webhook", boost::beast::http::verb::post));
	BOOST_CHECK_EQUAL(boost::beast::http::status::conflict, resp.result());
	BOOST_CHECK_EQUAL(nlohmann::json::parse(resp.body()).at("code").get<std::string>(), "webhook_not_configured");

	resp = route.OnRequest(MakeRequest("/api/alerts/webhook"));
	const auto body = nlohmann::json::parse(resp.body());
	BOOST_CHECK_EQUAL(body.at("pending").get<bool>(), false);
	BOOST_CHECK(body.at("last_delivery").is_null());
}

BOOST_AUTO_TEST_CASE(Webhook_TestIsQueuedAndItsResultReported)
{
	// Port 9 (discard) on loopback: nothing listens there, so the request is refused.
	auto sink = std::make_shared<Alerting::WebhookSink>(io, [] { return Alerting::WebhookConfig{ .url = "http://127.0.0.1:9/x" }; });
	HTTP::WebRoute_AlertsWebhook route(sink);

	const auto resp = route.OnRequest(MakeRequest("/api/alerts/webhook", boost::beast::http::verb::post));
	BOOST_CHECK_EQUAL(boost::beast::http::status::accepted, resp.result());
	BOOST_CHECK_EQUAL(nlohmann::json::parse(route.OnRequest(MakeRequest("/api/alerts/webhook")).body()).at("pending").get<bool>(), true);

	for (int i = 0; i < 100 && sink->IsPending(); ++i)
	{
		io.run_one_for(std::chrono::milliseconds(50));
	}

	const auto body = nlohmann::json::parse(route.OnRequest(MakeRequest("/api/alerts/webhook")).body());
	BOOST_CHECK_EQUAL(body.at("pending").get<bool>(), false);
	BOOST_CHECK_EQUAL(body.at("last_delivery").at("ok").get<bool>(), false);
	BOOST_CHECK(body.at("last_delivery").at("http_status").is_null());
	BOOST_CHECK(body.at("last_delivery").at("error").is_string());
}

BOOST_AUTO_TEST_SUITE_END()
