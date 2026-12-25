#include <chrono>
#include <filesystem>
#include <memory>
#include <string>
#include <system_error>
#include <utility>

#include <boost/test/unit_test.hpp>

#include <boost/asio/io_context.hpp>
#include <boost/beast/core/error.hpp>
#include <boost/beast/core/flat_buffer.hpp>
#include <boost/beast/http/error.hpp>
#include <boost/beast/http/read.hpp>
#include <boost/beast/http/verb.hpp>
#include <boost/beast/http/write.hpp>
#include <nlohmann/json.hpp>

#include "http/server/server_types.h"
#include "http/webroute_schedules.h"
#include "options/options_scheduling_options.h"
#include "scheduling/schedule.h"
#include "scheduling/scheduler_service.h"

#include "mocks/mock_beast_basicstream_with_timeout.h"
#include "support/unit_test_hublocatorinjector.h"

using namespace AqualinkAutomate;

//=============================================================================
// /api/schedules and /api/schedules/{uuid}: the rules the routes add on top of
// schedule parsing for triggers and conditions.
//=============================================================================

namespace
{
	using Verb = boost::beast::http::verb;
	using Status = boost::beast::http::status;

	struct SchedulesRouteFixture : Test::HubLocatorInjector
	{
		Options::Scheduling::SchedulingSettings settings;
		boost::asio::io_context io;
		std::shared_ptr<Scheduling::SchedulerService> service;

		SchedulesRouteFixture()
		{
			settings.schedules_file = (std::filesystem::temp_directory_path() / "aqualink_schedules_route_test.json").string();
			RemoveFiles();
			service = std::make_shared<Scheduling::SchedulerService>(io, *this, settings);
		}

		~SchedulesRouteFixture() { RemoveFiles(); }

		void RemoveFiles() const
		{
			std::error_code ec;
			std::filesystem::remove(settings.schedules_file, ec);
			std::filesystem::remove(settings.schedules_file + ".tmp", ec);
		}

		static HTTP::Response RoundTrip(HTTP::Message msg)
		{
			boost::asio::io_context ioc;
			auto exec = ioc.get_executor();
			Test::MockBeastBasicStreamWithTimeout client_stream(exec);
			Test::MockBeastBasicStreamWithTimeout server_stream(exec);
			server_stream.connect(client_stream);

			boost::beast::error_code ec;
			boost::beast::write(server_stream, std::move(msg), ec);
			BOOST_REQUIRE_MESSAGE(!ec, "write: " << ec.message());
			server_stream.close();
			ioc.poll();

			HTTP::Response resp;
			boost::beast::flat_buffer buf;
			boost::beast::http::read(client_stream, buf, resp, ec);
			BOOST_REQUIRE_MESSAGE(!ec || ec == boost::beast::http::error::end_of_stream, "read: " << ec.message());
			return resp;
		}

		// An empty uuid addresses the collection.
		HTTP::Response Send(Verb verb, const std::string& uuid, const nlohmann::json& body) const
		{
			HTTP::Request req;
			req.version(11);
			req.method(verb);
			req.target(uuid.empty() ? std::string{ "/api/schedules" } : "/api/schedules/" + uuid);
			req.set(boost::beast::http::field::host, "localhost.localdomain");
			req.body() = body.dump();
			req.prepare_payload();

			if (uuid.empty())
			{
				HTTP::WebRoute_Schedules route(service);
				return RoundTrip(route.OnRequest(req));
			}
			HTTP::WebRoute_Schedule route(service);
			return RoundTrip(route.OnRequest(req));
		}

		static nlohmann::json Body(nlohmann::json trigger)
		{
			return nlohmann::json{
				{ "name", "party" },
				{ "trigger", std::move(trigger) },
				{ "action", { { "type", "button_on" }, { "target", "Pool Light" } } },
			};
		}
	};
}
// anonymous namespace

BOOST_FIXTURE_TEST_SUITE(TestSuite_HttpRoutes_Schedules, SchedulesRouteFixture)

BOOST_AUTO_TEST_CASE(Post_Once_ReturnsTheTriggerAndNextRun)
{
	const auto resp = Send(Verb::post, "", Body({ { "type", "once" }, { "date", "2099-12-31" }, { "time_local", "20:00" } }));
	BOOST_REQUIRE(Status::created == resp.result());

	const auto json = nlohmann::json::parse(resp.body());
	BOOST_CHECK_EQUAL(json["trigger"]["date"].get<std::string>(), "2099-12-31");
	BOOST_CHECK_EQUAL(json["next_run_local"].get<std::string>(), "2099-12-31T20:00");
}

BOOST_AUTO_TEST_CASE(Once_InThePast_IsRejectedOnlyWhileEnabled)
{
	auto body = Body({ { "type", "once" }, { "date", "2020-01-01" }, { "time_local", "20:00" } });
	BOOST_CHECK(Status::bad_request == Send(Verb::post, "", body).result());
	BOOST_CHECK(service->List().empty());

	// A one-off that has run stays in the list, disabled, and must stay editable.
	body["enabled"] = false;
	BOOST_CHECK(Status::created == Send(Verb::post, "", body).result());
}

BOOST_AUTO_TEST_CASE(Put_WithoutATrigger_CannotTurnAOneOffIntoAWeeklySchedule)
{
	const auto created = nlohmann::json::parse(Send(Verb::post, "", Body({ { "type", "sun" }, { "event", "sunset" }, { "days_of_week", 127 } })).body());
	const auto uuid = created["uuid"].get<std::string>();

	nlohmann::json weekly{
		{ "name", "party" }, { "days_of_week", 127 }, { "time_local", "08:00" },
		{ "action", { { "type", "button_on" }, { "target", "Pool Light" } } },
	};
	BOOST_CHECK(Status::bad_request == Send(Verb::put, uuid, weekly).result());
	BOOST_CHECK(Scheduling::TriggerType::Sun == service->Get(uuid)->trigger);

	// Saying so explicitly is allowed.
	weekly["trigger"] = { { "type", "weekly" } };
	BOOST_CHECK(Status::ok == Send(Verb::put, uuid, weekly).result());
	BOOST_CHECK(Scheduling::TriggerType::Weekly == service->Get(uuid)->trigger);
}

BOOST_AUTO_TEST_CASE(Put_WithoutConditions_CannotMakeAScheduleUnconditional)
{
	const nlohmann::json weekly{ { "type", "weekly" }, { "days_of_week", 127 }, { "time_local", "08:00" } };
	auto body = Body(weekly);
	body["conditions"] = nlohmann::json::array({ { { "reading", "air_temp" }, { "op", "above" }, { "value", 18 }, { "unit", "C" } } });
	const auto uuid = nlohmann::json::parse(Send(Verb::post, "", body).body())["uuid"].get<std::string>();

	BOOST_CHECK(Status::bad_request == Send(Verb::put, uuid, Body(weekly)).result());
	BOOST_CHECK_EQUAL(service->Get(uuid)->conditions.size(), 1u);

	body["conditions"] = nlohmann::json::array();
	BOOST_CHECK(Status::ok == Send(Verb::put, uuid, body).result());
	BOOST_CHECK(service->Get(uuid)->conditions.empty());
}

BOOST_AUTO_TEST_SUITE_END()
