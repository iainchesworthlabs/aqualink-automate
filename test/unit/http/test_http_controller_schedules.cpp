#include <algorithm>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include <boost/test/unit_test.hpp>

#include <boost/asio/io_context.hpp>
#include <boost/beast/core/error.hpp>
#include <boost/beast/core/flat_buffer.hpp>
#include <boost/beast/http/error.hpp>
#include <boost/beast/http/read.hpp>
#include <boost/beast/http/verb.hpp>
#include <boost/beast/http/write.hpp>
#include <boost/beast/version.hpp>

#include <nlohmann/json.hpp>

#include "http/server/server_types.h"
#include "http/webroute_controller_schedules.h"
#include "interfaces/icommanddispatcher.h"
#include "kernel/command_tracker.h"
#include "options/options_scheduling_options.h"
#include "scheduling/controller_schedule.h"
#include "scheduling/scheduler_service.h"

#include "mocks/mock_beast_basicstream_with_timeout.h"
#include "support/unit_test_hublocatorinjector.h"

using namespace AqualinkAutomate;

namespace
{
	// Recording dispatcher: captures controller-schedule writes and returns a configurable result.
	class StubDispatcher : public Interfaces::ICommandDispatcher
	{
	public:
		CommandResult result_to_return{ CommandResult::Success };
		std::vector<Scheduling::ControllerSchedule> created;
		std::vector<Scheduling::ControllerSchedule> deleted;
		std::vector<std::pair<Scheduling::ControllerSchedule, Scheduling::ControllerSchedule>> edited;

		CommandResult ToggleByUuid(const boost::uuids::uuid&) override { return CommandResult::Success; }
		CommandResult ToggleByLabel(const std::string&) override { return CommandResult::Success; }
		CommandResult CommandByUuid(const boost::uuids::uuid&, DeviceAction) override { return CommandResult::Success; }
		CommandResult CommandByLabel(const std::string&, DeviceAction) override { return CommandResult::Success; }
		CommandResult SetPoolSetpoint(std::uint8_t) override { return CommandResult::Success; }
		CommandResult SetSpaSetpoint(std::uint8_t) override { return CommandResult::Success; }
		CommandResult SetChlorinatorPercentage(std::uint8_t, AqualinkAutomate::Kernel::BodyOfWaterIds) override { return CommandResult::Success; }
		CommandResult SetChlorinatorBoost(bool) override { return CommandResult::Success; }
		CommandResult SetCirculationMode(Kernel::CirculationModes) override { return CommandResult::Success; }
		CommandResult SetHeaterMode(Kernel::BodyOfWaterIds, bool) override { return CommandResult::Success; }
		CommandResult SelectIAQPageButton(std::uint8_t) override { return CommandResult::Success; }
		CommandResult CreateControllerProgram(const Scheduling::ControllerSchedule& p) override { created.push_back(p); return result_to_return; }
		CommandResult DeleteControllerProgram(const Scheduling::ControllerSchedule& p) override { deleted.push_back(p); return result_to_return; }
		CommandResult EditControllerProgram(const Scheduling::ControllerSchedule& existing, const Scheduling::ControllerSchedule& desired) override { edited.emplace_back(existing, desired); return result_to_return; }
		CommandResult ReadControllerPrograms() override { ++reads; return result_to_return; }
		bool IsReadingControllerPrograms() const override { return is_reading; }
		int reads{ 0 };
		bool is_reading{ false };
		bool has_source{ true };
		bool HasControllerProgramSource() const override { return has_source; }
	};

	struct Fixture
	{
		std::shared_ptr<Scheduling::ControllerScheduleStore> store{ std::make_shared<Scheduling::ControllerScheduleStore>() };
		std::shared_ptr<StubDispatcher> dispatcher{ std::make_shared<StubDispatcher>() };
		std::shared_ptr<Scheduling::SchedulerService> service;   // null: the app has no schedules file

		Fixture()
		{
			Scheduling::ControllerSchedule s;
			s.id = "iaq-A-1"; s.target = "Pool Heat"; s.group = "A"; s.days_of_week = 0x7f;
			s.on_hour = 11; s.on_minute = 0; s.off_hour = 14; s.off_minute = 0;
			store->Replace(Scheduling::ControllerScheduleStatus::Available, { s }, "A");
		}

		static HTTP::Request MakeRequest(boost::beast::http::verb verb, const std::string& target, const std::string& body)
		{
			HTTP::Request req;
			req.version(11);
			req.method(verb);
			req.target(target);
			req.set(boost::beast::http::field::host, "localhost.localdomain");
			req.set(boost::beast::http::field::user_agent, BOOST_BEAST_VERSION_STRING);
			req.set(boost::beast::http::field::content_type, "application/json");
			req.body() = body;
			req.prepare_payload();
			return req;
		}

		static HTTP::Response Serialize(HTTP::Message msg)
		{
			boost::asio::io_context ioc;
			auto exec = ioc.get_executor();
			Test::MockBeastBasicStreamWithTimeout client_stream(exec);
			Test::MockBeastBasicStreamWithTimeout server_stream(exec);
			server_stream.connect(client_stream);

			boost::beast::error_code ec;
			boost::beast::write(server_stream, std::move(msg), ec);
			BOOST_REQUIRE_MESSAGE(!ec, "write response: " << ec.message());
			server_stream.close();
			ioc.poll();

			HTTP::Response resp;
			boost::beast::flat_buffer read_buffer;
			boost::beast::http::read(client_stream, read_buffer, resp, ec);
			BOOST_REQUIRE_MESSAGE(!ec || ec == boost::beast::http::error::end_of_stream, "read response: " << ec.message());
			return resp;
		}

		HTTP::Response Collection(boost::beast::http::verb verb, const std::string& body = "")
		{
			HTTP::WebRoute_ControllerSchedules route(store, dispatcher, {}, service);
			return Serialize(route.OnRequest(MakeRequest(verb, "/api/controller/schedules", body)));
		}
		HTTP::Response Item(boost::beast::http::verb verb, const std::string& id, const std::string& body = "")
		{
			HTTP::WebRoute_ControllerSchedule route(store, dispatcher, {}, service);
			return Serialize(route.OnRequest(MakeRequest(verb, "/api/controller/schedules/" + id, body)));
		}
	};

	constexpr auto k_get = boost::beast::http::verb::get;
	constexpr auto k_post = boost::beast::http::verb::post;
	constexpr auto k_put = boost::beast::http::verb::put;
	constexpr auto k_delete = boost::beast::http::verb::delete_;
}

BOOST_FIXTURE_TEST_SUITE(TestSuite_HttpRoutes_ControllerSchedules, Fixture)

BOOST_AUTO_TEST_CASE(Get_ListsWithStatusAndActiveGroup)
{
	auto resp = Collection(k_get);
	BOOST_CHECK_EQUAL(boost::beast::http::status::ok, resp.result());
	auto body = nlohmann::json::parse(resp.body(), nullptr, false);
	BOOST_REQUIRE(!body.is_discarded());
	BOOST_CHECK_EQUAL(body["status"].get<std::string>(), "available");
	BOOST_CHECK_EQUAL(body["active_group"].get<std::string>(), "A");
	BOOST_CHECK_EQUAL(body["unread_programs"].get<int>(), 0);
	BOOST_REQUIRE_EQUAL(body["schedules"].size(), 1u);
	BOOST_CHECK_EQUAL(body["schedules"][0]["target"].get<std::string>(), "Pool Heat");
}

BOOST_AUTO_TEST_CASE(Get_CountsTheProgramsThatThePanelCouldNotShow)
{
	store->Replace(Scheduling::ControllerScheduleStatus::Available, store->List(), "A", 2);
	auto body = nlohmann::json::parse(Collection(k_get).body());
	BOOST_CHECK_EQUAL(body["unread_programs"].get<int>(), 2);
	BOOST_CHECK_EQUAL(body["schedules"].size(), 1u);
}

BOOST_AUTO_TEST_CASE(Get_NothingReadAndNoPanel_ReportsUnsupported)
{
	store->Replace(Scheduling::ControllerScheduleStatus::PendingCapture, {});
	auto pending = nlohmann::json::parse(Collection(k_get).body());
	BOOST_CHECK_EQUAL(pending["status"].get<std::string>(), "pending_capture");

	dispatcher->has_source = false;
	auto unsupported = nlohmann::json::parse(Collection(k_get).body());
	BOOST_CHECK_EQUAL(unsupported["status"].get<std::string>(), "unsupported");
}

BOOST_AUTO_TEST_CASE(Refresh_MapsTheDispatchResult)
{
	using Result = Interfaces::ICommandDispatcher::CommandResult;
	const auto refresh = [this](boost::beast::http::verb verb)
	{
		HTTP::WebRoute_ControllerSchedulesRefresh route(dispatcher);
		return Serialize(route.OnRequest(MakeRequest(verb, "/api/controller/schedules/refresh", ""))).result();
	};

	BOOST_CHECK_EQUAL(boost::beast::http::status::ok, refresh(k_post));
	dispatcher->result_to_return = Result::Busy;
	BOOST_CHECK_EQUAL(boost::beast::http::status::conflict, refresh(k_post));
	dispatcher->result_to_return = Result::NoSerialAdapter;
	BOOST_CHECK_EQUAL(boost::beast::http::status::service_unavailable, refresh(k_post));
	BOOST_CHECK_EQUAL(boost::beast::http::status::method_not_allowed, refresh(k_get));
}

// A second browser can ask while a panel reads the programs. That must not start another read.
BOOST_AUTO_TEST_CASE(Refresh_DuringARead_JoinsIt)
{
	const auto tracker = std::make_shared<Kernel::CommandTracker>();
	tracker->Track({ .description = "another command" });
	HTTP::WebRoute_ControllerSchedulesRefresh route(dispatcher, tracker);
	dispatcher->is_reading = true;

	const auto resp = Serialize(route.OnRequest(MakeRequest(k_post, "/api/controller/schedules/refresh", "")));

	BOOST_CHECK_EQUAL(boost::beast::http::status::ok, resp.result());
	BOOST_CHECK(nlohmann::json::parse(resp.body()) == nlohmann::json({ { "status", "reading" } }));
	BOOST_CHECK_EQUAL(dispatcher->reads, 0);
}

BOOST_AUTO_TEST_CASE(Get_TellsIfAReadIsInProgress)
{
	BOOST_CHECK_EQUAL(nlohmann::json::parse(Collection(k_get).body())["reading"].get<bool>(), false);
	dispatcher->is_reading = true;
	BOOST_CHECK_EQUAL(nlohmann::json::parse(Collection(k_get).body())["reading"].get<bool>(), true);
}

BOOST_AUTO_TEST_CASE(Refresh_ReturnsTheIdOfTheReadCommand)
{
	const auto tracker = std::make_shared<Kernel::CommandTracker>();
	const auto id = tracker->Track({ .description = "read" });   // the real dispatcher does this
	HTTP::WebRoute_ControllerSchedulesRefresh route(dispatcher, tracker);

	const auto resp = Serialize(route.OnRequest(MakeRequest(k_post, "/api/controller/schedules/refresh", "")));
	BOOST_CHECK_EQUAL(id, nlohmann::json::parse(resp.body()).value("command_id", ""));
}

BOOST_AUTO_TEST_CASE(Post_Valid_QueuesCreate)
{
	auto resp = Collection(k_post, R"({"target":"Filter Pump","days_of_week":127,"on_local":"09:00","off_local":"17:00"})");
	BOOST_CHECK_EQUAL(boost::beast::http::status::ok, resp.result());
	BOOST_REQUIRE_EQUAL(dispatcher->created.size(), 1u);
	BOOST_CHECK_EQUAL(dispatcher->created[0].target, "Filter Pump");
	BOOST_CHECK_EQUAL(dispatcher->created[0].on_hour, 9);
	BOOST_CHECK_EQUAL(dispatcher->created[0].off_hour, 17);
	BOOST_CHECK_EQUAL(dispatcher->created[0].days_of_week, 0x7f);
}

BOOST_AUTO_TEST_CASE(Post_MissingTarget_Returns400_NoDispatch)
{
	auto resp = Collection(k_post, R"({"days_of_week":127,"on_local":"09:00","off_local":"17:00"})");
	BOOST_CHECK_EQUAL(boost::beast::http::status::bad_request, resp.result());
	BOOST_CHECK(dispatcher->created.empty());
}

BOOST_AUTO_TEST_CASE(Post_NotRepresentableDays_Returns400_WithBlockers)
{
	// Mon+Wed+Fri (0x15) cannot be represented on the controller.
	auto resp = Collection(k_post, R"({"target":"Filter Pump","days_of_week":21,"on_local":"09:00","off_local":"17:00"})");
	BOOST_CHECK_EQUAL(boost::beast::http::status::bad_request, resp.result());
	BOOST_CHECK(dispatcher->created.empty());
	auto body = nlohmann::json::parse(resp.body(), nullptr, false);
	BOOST_REQUIRE(!body.is_discarded());
	BOOST_REQUIRE(body.contains("blockers"));
	const auto blockers = body["blockers"];
	BOOST_CHECK(std::find(blockers.begin(), blockers.end(), "day_selection_not_expressible") != blockers.end());
}

BOOST_AUTO_TEST_CASE(Post_BadTime_Returns400)
{
	auto resp = Collection(k_post, R"({"target":"Filter Pump","days_of_week":127,"on_local":"9 o'clock","off_local":"17:00"})");
	BOOST_CHECK_EQUAL(boost::beast::http::status::bad_request, resp.result());
	BOOST_CHECK(dispatcher->created.empty());
}

BOOST_AUTO_TEST_CASE(Post_DispatchNoWriter_Returns503)
{
	dispatcher->result_to_return = Interfaces::ICommandDispatcher::CommandResult::NoSerialAdapter;
	auto resp = Collection(k_post, R"({"target":"Filter Pump","days_of_week":127,"on_local":"09:00","off_local":"17:00"})");
	BOOST_CHECK_EQUAL(boost::beast::http::status::service_unavailable, resp.result());
	BOOST_REQUIRE_EQUAL(dispatcher->created.size(), 1u);   // the value still reached the dispatcher
}

BOOST_AUTO_TEST_CASE(Put_Collection_Returns405)
{
	BOOST_CHECK_EQUAL(boost::beast::http::status::method_not_allowed, Collection(k_put, "{}").result());
}

BOOST_AUTO_TEST_CASE(Delete_KnownId_QueuesDelete)
{
	auto resp = Item(k_delete, "iaq-A-1");
	BOOST_CHECK_EQUAL(boost::beast::http::status::ok, resp.result());
	BOOST_REQUIRE_EQUAL(dispatcher->deleted.size(), 1u);
	BOOST_CHECK_EQUAL(dispatcher->deleted[0].target, "Pool Heat");
}

BOOST_AUTO_TEST_CASE(Delete_UnknownId_Returns404)
{
	auto resp = Item(k_delete, "iaq-A-999");
	BOOST_CHECK_EQUAL(boost::beast::http::status::not_found, resp.result());
	BOOST_CHECK(dispatcher->deleted.empty());
}

BOOST_AUTO_TEST_CASE(Put_KnownId_Valid_QueuesEdit)
{
	// The fixture's existing program is iaq-A-1 (Pool Heat, All days, 11:00->14:00).
	auto resp = Item(k_put, "iaq-A-1", R"({"target":"Pool Heat","days_of_week":127,"on_local":"11:00","off_local":"15:00"})");
	BOOST_CHECK_EQUAL(boost::beast::http::status::ok, resp.result());
	BOOST_REQUIRE_EQUAL(dispatcher->edited.size(), 1u);
	// existing resolved from the store...
	BOOST_CHECK_EQUAL(dispatcher->edited[0].first.id, "iaq-A-1");
	BOOST_CHECK_EQUAL(dispatcher->edited[0].first.target, "Pool Heat");
	BOOST_CHECK_EQUAL(dispatcher->edited[0].first.off_hour, 14);
	// ...desired parsed from the body.
	BOOST_CHECK_EQUAL(dispatcher->edited[0].second.target, "Pool Heat");
	BOOST_CHECK_EQUAL(dispatcher->edited[0].second.off_hour, 15);
	BOOST_CHECK_EQUAL(dispatcher->edited[0].second.days_of_week, 0x7f);
}

BOOST_AUTO_TEST_CASE(Put_UnknownId_Returns404_NoDispatch)
{
	auto resp = Item(k_put, "iaq-A-999", R"({"target":"Pool Heat","days_of_week":127,"on_local":"11:00","off_local":"15:00"})");
	BOOST_CHECK_EQUAL(boost::beast::http::status::not_found, resp.result());
	BOOST_CHECK(dispatcher->edited.empty());
}

BOOST_AUTO_TEST_CASE(Put_NotRepresentableDays_Returns400_WithBlockers_NoDispatch)
{
	// Mon+Wed+Fri (0x15) is not controller-representable.
	auto resp = Item(k_put, "iaq-A-1", R"({"target":"Pool Heat","days_of_week":21,"on_local":"11:00","off_local":"15:00"})");
	BOOST_CHECK_EQUAL(boost::beast::http::status::bad_request, resp.result());
	BOOST_CHECK(dispatcher->edited.empty());
	auto body = nlohmann::json::parse(resp.body(), nullptr, false);
	BOOST_REQUIRE(!body.is_discarded());
	BOOST_REQUIRE(body.contains("blockers"));
	const auto blockers = body["blockers"];
	BOOST_CHECK(std::find(blockers.begin(), blockers.end(), "day_selection_not_expressible") != blockers.end());
}

BOOST_AUTO_TEST_CASE(Put_ChangedTarget_Returns400_NoDispatch)
{
	auto resp = Item(k_put, "iaq-A-1", R"({"target":"Spa Heat","days_of_week":127,"on_local":"11:00","off_local":"14:00"})");
	BOOST_CHECK_EQUAL(boost::beast::http::status::bad_request, resp.result());
	BOOST_CHECK(dispatcher->edited.empty());
}

BOOST_AUTO_TEST_CASE(Put_BadBody_Returns400_NoDispatch)
{
	auto resp = Item(k_put, "iaq-A-1", R"({"target":"Pool Heat","days_of_week":127,"on_local":"11 o'clock","off_local":"15:00"})");
	BOOST_CHECK_EQUAL(boost::beast::http::status::bad_request, resp.result());
	BOOST_CHECK(dispatcher->edited.empty());
}

BOOST_AUTO_TEST_CASE(FiltrationRun_TheMarkIsStoredByTheApp)
{
	Test::HubLocatorInjector hubs;
	hubs.Register<Interfaces::ICommandDispatcher>(dispatcher);
	Options::Scheduling::SchedulingSettings settings;
	settings.schedules_file = (std::filesystem::temp_directory_path() / "aqualink_filtration_route_test.json").string();
	std::filesystem::remove(settings.schedules_file);
	boost::asio::io_context io;
	service = std::make_shared<Scheduling::SchedulerService>(io, hubs, settings);

	auto program = store->List().front();
	const auto is_marked = [this] { return nlohmann::json::parse(Collection(k_get).body())["schedules"][0]["filtration_run"].get<bool>(); };
	BOOST_CHECK(!is_marked());

	// Only the mark changes: the panel gets no command.
	auto body = Scheduling::ToJson(program);
	body["filtration_run"] = true;
	auto response = Item(k_put, program.id, body.dump());
	BOOST_CHECK_EQUAL(boost::beast::http::status::ok, response.result());
	BOOST_CHECK_EQUAL(nlohmann::json::parse(response.body())["status"].get<std::string>(), "saved");
	BOOST_CHECK(dispatcher->edited.empty());
	BOOST_CHECK(is_marked());

	// New times without a mark in the body: the program keeps its mark.
	auto moved = program;
	moved.off_hour = 13;
	Item(k_put, program.id, Scheduling::ToJson(moved).dump());
	BOOST_CHECK_EQUAL(dispatcher->edited.size(), 1U);
	BOOST_CHECK(service->IsFiltrationRun(moved));

	// The panel refuses the deletion, and then accepts it.
	dispatcher->result_to_return = Interfaces::ICommandDispatcher::CommandResult::Busy;
	Item(k_delete, program.id);
	BOOST_CHECK(is_marked());
	dispatcher->result_to_return = Interfaces::ICommandDispatcher::CommandResult::Success;
	Item(k_delete, program.id);
	BOOST_CHECK(!is_marked());

	body["on_local"] = "09:00";
	Collection(k_post, body.dump());
	BOOST_REQUIRE_EQUAL(dispatcher->created.size(), 1U);
	BOOST_CHECK(service->IsFiltrationRun(dispatcher->created.front()));

	std::filesystem::remove(settings.schedules_file);
}

BOOST_AUTO_TEST_SUITE_END()
