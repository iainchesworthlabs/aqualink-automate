#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>
#include <system_error>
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

#include "http/server/server_types.h"
#include "http/webroute_controller_schedule_adopt.h"
#include "interfaces/icommanddispatcher.h"
#include "kernel/auxillary_devices/auxillary_device.h"
#include "kernel/auxillary_devices/stable_id.h"
#include "kernel/auxillary_traits/auxillary_traits_types.h"
#include "kernel/data_hub.h"
#include "kernel/command_tracker.h"
#include "options/options_scheduling_options.h"
#include "scheduling/controller_schedule.h"
#include "scheduling/schedule.h"
#include "scheduling/scheduler_service.h"

#include "mocks/mock_beast_basicstream_with_timeout.h"
#include "support/unit_test_hublocatorinjector.h"

using namespace AqualinkAutomate;

namespace
{
	class StubDispatcher : public Interfaces::ICommandDispatcher
	{
	public:
		std::vector<Scheduling::ControllerSchedule> created;
		std::vector<Scheduling::ControllerSchedule> deleted;
		CommandResult delete_result{ CommandResult::Success };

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
		CommandResult CreateControllerProgram(const Scheduling::ControllerSchedule& p) override { created.push_back(p); return CommandResult::Success; }
		CommandResult DeleteControllerProgram(const Scheduling::ControllerSchedule& p) override { deleted.push_back(p); return delete_result; }
		CommandResult EditControllerProgram(const Scheduling::ControllerSchedule&, const Scheduling::ControllerSchedule&) override { return CommandResult::Success; }
		CommandResult ReadControllerPrograms() override { return CommandResult::Success; }
		bool HasControllerProgramSource() const override { return true; }
	};

	struct Fixture : Test::HubLocatorInjector
	{
		Options::Scheduling::SchedulingSettings settings;
		boost::asio::io_context io;
		std::shared_ptr<Scheduling::SchedulerService> service;
		std::shared_ptr<Kernel::DataHub> data_hub;   // null in most tests: no check of the device
		std::shared_ptr<StubDispatcher> dispatcher{ std::make_shared<StubDispatcher>() };
		std::shared_ptr<Kernel::CommandTracker> tracker{ std::make_shared<Kernel::CommandTracker>() };
		std::shared_ptr<Scheduling::ControllerScheduleStore> store{ std::make_shared<Scheduling::ControllerScheduleStore>() };

		Fixture()
		{
			settings.schedules_file = (std::filesystem::temp_directory_path() / "aqualink_adopt_route_test.json").string();
			std::error_code ec;
			std::filesystem::remove(settings.schedules_file, ec);
			service = std::make_shared<Scheduling::SchedulerService>(io, *this, settings);
		}
		~Fixture()
		{
			std::error_code ec;
			std::filesystem::remove(settings.schedules_file, ec);
			std::filesystem::remove(settings.schedules_file + ".tmp", ec);
		}

		void ControllerLists(int on_hour, int off_hour)
		{
			Scheduling::ControllerSchedule program;
			program.id = "iaq-A-1"; program.name = "Filter Pump"; program.target = "Filter Pump";
			program.days_of_week = 0x1f; program.on_hour = on_hour; program.off_hour = off_hour;
			store->Replace(Scheduling::ControllerScheduleStatus::Available, { program }, "A");
		}

		HTTP::Response Adopt(const std::string& id)
		{
			HTTP::WebRoute_ControllerScheduleAdopt route(store, service, dispatcher, data_hub, tracker);

			HTTP::Request req;
			req.version(11);
			req.method(boost::beast::http::verb::post);
			req.target("/api/controller/schedules/" + id + "/adopt");
			req.set(boost::beast::http::field::host, "localhost.localdomain");
			req.set(boost::beast::http::field::user_agent, BOOST_BEAST_VERSION_STRING);
			req.prepare_payload();

			HTTP::Message msg = route.OnRequest(req);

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
	};
}

BOOST_FIXTURE_TEST_SUITE(TestSuite_HttpRoutes_ControllerScheduleAdopt, Fixture)

BOOST_AUTO_TEST_CASE(Adopt_ReturnsTheIdOfTheDeleteCommand)
{
	ControllerLists(9, 17);
	const auto id = tracker->Track({ .description = "delete" });   // the real dispatcher does this
	BOOST_CHECK_EQUAL(id, nlohmann::json::parse(Adopt("iaq-A-1").body()).value("command_id", ""));
}

BOOST_AUTO_TEST_CASE(Adopt_CreatesTheAppPairThenDeletesTheProgram)
{
	ControllerLists(9, 17);
	BOOST_CHECK_EQUAL(boost::beast::http::status::ok, Adopt("iaq-A-1").result());

	const auto schedules = service->List();
	BOOST_REQUIRE_EQUAL(schedules.size(), 2u);
	BOOST_CHECK(schedules[0].action.type == Scheduling::ActionType::ButtonOn);
	BOOST_CHECK_EQUAL(schedules[0].hour, 9);
	BOOST_CHECK(schedules[1].action.type == Scheduling::ActionType::ButtonOff);
	BOOST_CHECK_EQUAL(schedules[1].hour, 17);
	BOOST_CHECK_EQUAL(static_cast<int>(schedules[1].days_of_week), 0x1f);
	BOOST_REQUIRE_EQUAL(dispatcher->deleted.size(), 1u);
	BOOST_CHECK_EQUAL(dispatcher->deleted[0].id, "iaq-A-1");
}

BOOST_AUTO_TEST_CASE(Adopt_WhenTheDeleteIsNotAccepted_LeavesNoAppCopy)
{
	ControllerLists(9, 17);
	dispatcher->delete_result = StubDispatcher::CommandResult::Busy;
	BOOST_CHECK_EQUAL(boost::beast::http::status::conflict, Adopt("iaq-A-1").result());
	BOOST_CHECK(service->List().empty());
}

BOOST_AUTO_TEST_CASE(Adopt_UnknownOrZeroLengthProgram_IsRefused)
{
	BOOST_CHECK_EQUAL(boost::beast::http::status::not_found, Adopt("iaq-A-1").result());
	ControllerLists(13, 13);
	BOOST_CHECK_EQUAL(boost::beast::http::status::unprocessable_entity, Adopt("iaq-A-1").result());
	BOOST_CHECK(service->List().empty());
	BOOST_CHECK(dispatcher->deleted.empty());
}

namespace
{
	// Two auxiliaries with one name, as on a panel with several swim jets.
	std::shared_ptr<Kernel::AuxillaryDevice> AddAux(Kernel::DataHub& data_hub, const std::string& hardware_label, const std::string& label)
	{
		auto device = std::make_shared<Kernel::AuxillaryDevice>(Kernel::DeriveStableUuid(hardware_label));
		device->AuxillaryTraits.Set(Kernel::AuxillaryTraitsTypes::AuxillaryTypeTrait{}, Kernel::AuxillaryTraitsTypes::AuxillaryTypes::Auxillary);
		device->AuxillaryTraits.Set(Kernel::AuxillaryTraitsTypes::LabelTrait{}, label);
		device->AuxillaryTraits.Set(Kernel::AuxillaryTraitsTypes::HardwareLabelTrait{}, hardware_label);
		data_hub.Devices.Add(device);
		return device;
	}
}
// anonymous namespace

BOOST_AUTO_TEST_CASE(Adopt_NameOfSeveralAuxillaries_IsRefused)
{
	data_hub = Find<Kernel::DataHub>();
	AddAux(*data_hub, "Aux2", "Filter Pump");
	AddAux(*data_hub, "Aux3", "Filter Pump");
	ControllerLists(9, 17);

	const auto response = Adopt("iaq-A-1");
	BOOST_CHECK_EQUAL(boost::beast::http::status::unprocessable_entity, response.result());
	BOOST_CHECK_EQUAL("ambiguous_name", nlohmann::json::parse(response.body()).value("reason", ""));
	BOOST_CHECK(service->List().empty());
	BOOST_CHECK(dispatcher->deleted.empty());
}

BOOST_AUTO_TEST_SUITE_END()
