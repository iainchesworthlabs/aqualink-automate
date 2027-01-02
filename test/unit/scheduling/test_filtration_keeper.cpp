#include <chrono>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <string>
#include <system_error>
#include <vector>

#include <boost/asio/io_context.hpp>
#include <boost/test/unit_test.hpp>
#include <boost/uuid/uuid.hpp>

#include "interfaces/icommanddispatcher.h"
#include "kernel/auxillary_devices/auxillary_device.h"
#include "kernel/auxillary_devices/heater_status.h"
#include "kernel/auxillary_devices/pump_status.h"
#include "kernel/auxillary_traits/auxillary_traits_types.h"
#include "kernel/circulation.h"
#include "kernel/data_hub.h"
#include "kernel/pool_configurations.h"
#include "options/options_scheduling_options.h"
#include "scheduling/controller_schedule.h"
#include "scheduling/filtration_keeper.h"
#include "scheduling/local_time.h"
#include "scheduling/scheduler_service.h"

#include "support/unit_test_hublocatorinjector.h"

using namespace AqualinkAutomate;
using namespace AqualinkAutomate::Kernel;
using namespace AqualinkAutomate::Scheduling;
using namespace std::chrono_literals;

namespace
{
	struct PumpDispatcher : Interfaces::ICommandDispatcher
	{
		std::vector<DeviceAction> pump_commands;
		CommandResult result{ CommandResult::Success };
		std::function<void()> on_started;     // the real dispatcher tells the hub at once

		CommandResult ToggleByUuid(const boost::uuids::uuid&) override { return CommandResult::Success; }
		CommandResult ToggleByLabel(const std::string&) override { return CommandResult::Success; }
		CommandResult CommandByUuid(const boost::uuids::uuid&, DeviceAction action) override 
		{
			pump_commands.push_back(action);
			if (DeviceAction::On == action) { on_started(); }
			return result;
		}
		CommandResult CommandByLabel(const std::string&, DeviceAction) override { return CommandResult::Success; }
		CommandResult SetPoolSetpoint(std::uint8_t) override { return CommandResult::Success; }
		CommandResult SetSpaSetpoint(std::uint8_t) override { return CommandResult::Success; }
		CommandResult SetChlorinatorPercentage(std::uint8_t, BodyOfWaterIds) override { return CommandResult::Success; }
		CommandResult SetChlorinatorBoost(bool) override { return CommandResult::Success; }
		CommandResult SetCirculationMode(CirculationModes) override { return CommandResult::Success; }
		CommandResult SetHeaterMode(BodyOfWaterIds, bool) override { return CommandResult::Success; }
		CommandResult SelectIAQPageButton(std::uint8_t) override { return CommandResult::Success; }
		CommandResult CreateControllerProgram(const ControllerSchedule&) override { return CommandResult::Success; }
		CommandResult DeleteControllerProgram(const ControllerSchedule&) override { return CommandResult::Success; }
		CommandResult EditControllerProgram(const ControllerSchedule&, const ControllerSchedule&) override { return CommandResult::Success; }
		CommandResult ReadControllerPrograms() override { return CommandResult::Success; }
		bool HasControllerProgramSource() const override { return true; }
	};

	ControllerSchedule Program(const std::string& target, int on_hour, int off_hour)
	{
		ControllerSchedule program;
		program.target = target;
		program.group = "A";
		program.days_of_week = 0x7f;
		program.on_hour = on_hour;
		program.off_hour = off_hour;
		return program;
	}

	// The panel of the recordings: the pump runs from 11:00 to 15:00, pool heat to 14:00, then solar heat.
	struct FiltrationFixture : Test::HubLocatorInjector
	{
		using Status = FiltrationKeeper::Status;
		using Action = Interfaces::ICommandDispatcher::DeviceAction;

		const ControllerSchedule pump_program = Program(AuxillaryTraitsTypes::LabelTrait::COMMON_LABEL_FILTER_PUMP, 11, 15);
		std::shared_ptr<PumpDispatcher> dispatcher{ std::make_shared<PumpDispatcher>() };
		std::shared_ptr<ControllerScheduleStore> store{ std::make_shared<ControllerScheduleStore>() };
		std::shared_ptr<DataHub> hub;
		std::shared_ptr<AuxillaryDevice> pump;
		std::shared_ptr<AuxillaryDevice> pool_heat;
		std::shared_ptr<AuxillaryDevice> solar_heat;
		boost::asio::io_context io;
		Options::Scheduling::SchedulingSettings settings;
		std::shared_ptr<SchedulerService> service;
		std::unique_ptr<FiltrationKeeper> keeper;

		std::chrono::system_clock::time_point now{ FromLocal(2026, 1, 7, 10, 50) };
		std::chrono::steady_clock::time_point steady_now{ std::chrono::steady_clock::now() };

		FiltrationFixture()
		{
			this->Register<Interfaces::ICommandDispatcher>(dispatcher);
			settings.schedules_file = (std::filesystem::temp_directory_path() / "aqualink_filtration_test.json").string();
			RemoveFile();

			hub = this->Find<DataHub>();
			dispatcher->on_started = [this] { hub->NoteFilterPumpCommandedOn(steady_now); };
			hub->ApplyPoolConfiguration(PoolConfigurations::DualBody_SharedEquipment, ConfigurationSource::UserSpecified);
			pump = std::make_shared<AuxillaryDevice>(AuxillaryTraitsTypes::AuxillaryTypes::Pump, AuxillaryTraitsTypes::LabelTrait::COMMON_LABEL_FILTER_PUMP);
			pump->AuxillaryTraits.Set(AuxillaryTraitsTypes::PumpTypeTrait{}, PumpTypes::FilterCirculation);
			hub->Devices.Add(pump);
			pool_heat = AddHeater("Pool Heat");
			solar_heat = AddHeater("Solar Heat");
			SetPump(false);

			store->Replace(ControllerScheduleStatus::Available, { pump_program, Program("Pool Heat", 11, 14), Program("Solar Heat", 14, 11) }, "A");
			service = std::make_shared<SchedulerService>(io, *this, settings);
			BOOST_REQUIRE(service->SetFiltrationRun(pump_program, true));
			keeper = std::make_unique<FiltrationKeeper>(*this, store, service);
		}

		~FiltrationFixture() { RemoveFile(); }

		void RemoveFile() const
		{
			std::error_code ec;
			std::filesystem::remove(settings.schedules_file, ec);
		}

		std::shared_ptr<AuxillaryDevice> AddHeater(const std::string& name)
		{
			auto heater = std::make_shared<AuxillaryDevice>(AuxillaryTraitsTypes::AuxillaryTypes::Heater, name);
			heater->AuxillaryTraits.Set(AuxillaryTraitsTypes::BodyOfWaterTrait{}, BodyOfWaterIds::Pool);
			hub->Devices.Add(heater);
			SetHeater(heater, HeaterStatuses::Off);
			return heater;
		}

		void SetPump(bool is_on)
		{
			using enum PumpStatuses;
			pump->AuxillaryTraits.Set(AuxillaryTraitsTypes::PumpStatusTrait{}, is_on ? Running : Off);
		}

		static void SetHeater(const std::shared_ptr<AuxillaryDevice>& heater, HeaterStatuses status)
		{
			heater->AuxillaryTraits.Set(AuxillaryTraitsTypes::HeaterStatusTrait{}, status);
		}

		void Run(std::chrono::seconds duration)
		{
			constexpr std::chrono::seconds STEP{ 5 };
			for (auto passed = 0s; passed < duration; passed += STEP)
			{
				now += STEP;
				steady_now += STEP;
				hub->UpdatePanelActivity(steady_now);
				keeper->Update(now, steady_now);
			}
		}

		void RunUntil(int hour, int minute)
		{
			Run(std::chrono::duration_cast<std::chrono::seconds>(FromLocal(2026, 1, 7, hour, minute) - now));
		}

		// 11:00: the programs start. 12:27: the water has the set temperature. 12:32: the panel stops the pump.
		void StopAtTemperature()
		{
			StartPrograms();
			RunUntil(12, 27);
			SetHeater(pool_heat, HeaterStatuses::Enabled);
			RunUntil(12, 32);
			SetPump(false);
			Run(5s);
		}

		void StartPrograms()
		{
			RunUntil(11, 0);
			SetPump(true);
			SetHeater(pool_heat, HeaterStatuses::Heating);
			Run(5s);
		}

		void RestartPump()
		{
			Run(70s);
			BOOST_REQUIRE_EQUAL(dispatcher->pump_commands.size(), 1U);
			BOOST_REQUIRE(Action::On == dispatcher->pump_commands.front());
			SetPump(true);
			Run(5s);
		}
	};
}

BOOST_FIXTURE_TEST_SUITE(TestSuite_FiltrationKeeper, FiltrationFixture)

BOOST_AUTO_TEST_CASE(PanelStopsThePumpAtTheSetTemperature_ThePumpStartsAgain)
{
	BOOST_CHECK(Status::Idle == keeper->CurrentStatus());
	StopAtTemperature();
	BOOST_CHECK(Status::Restarting == keeper->CurrentStatus());
	BOOST_CHECK(dispatcher->pump_commands.empty());

	RestartPump();
	BOOST_CHECK(Status::Running == keeper->CurrentStatus());
	BOOST_CHECK_EQUAL(keeper->Restarts(), 1);
	BOOST_CHECK_EQUAL(dispatcher->pump_commands.size(), 1U);
}

BOOST_AUTO_TEST_CASE(PanelStopsThePumpAfterTheHeaterProgram_ThePumpStartsAgain)
{
	StartPrograms();
	RunUntil(14, 0);
	SetHeater(pool_heat, HeaterStatuses::Off);
	SetHeater(solar_heat, HeaterStatuses::Enabled);
	RunUntil(14, 5);
	SetPump(false);
	Run(5s);
	RestartPump();
	BOOST_CHECK(Status::Running == keeper->CurrentStatus());
}

BOOST_AUTO_TEST_CASE(ThePumpIsOnAfterTheProgram_TheAppSwitchesItOffOnce)
{
	StopAtTemperature();
	RestartPump();
	RunUntil(14, 0);
	SetHeater(pool_heat, HeaterStatuses::Off);
	RunUntil(15, 9);
	BOOST_CHECK_EQUAL(dispatcher->pump_commands.size(), 1U);
	RunUntil(15, 30);
	BOOST_REQUIRE_EQUAL(dispatcher->pump_commands.size(), 2U);
	BOOST_CHECK(Action::Off == dispatcher->pump_commands.back());
}

BOOST_AUTO_TEST_CASE(ThePanelEndsTheProgram_TheAppDoesNothing)
{
	StopAtTemperature();
	RestartPump();
	RunUntil(14, 56);   // the clock of the panel is 4 minutes fast
	SetPump(false);
	RunUntil(15, 30);
	BOOST_CHECK_EQUAL(dispatcher->pump_commands.size(), 1U);
	BOOST_CHECK(Status::Idle == keeper->CurrentStatus());
}

BOOST_AUTO_TEST_CASE(ThePumpWasNotRestarted_TheAppNeverSwitchesItOff)
{
	StartPrograms();
	SetHeater(pool_heat, HeaterStatuses::Off);
	RunUntil(15, 45);
	BOOST_CHECK(dispatcher->pump_commands.empty());
}

BOOST_AUTO_TEST_CASE(APersonStopsThePump_ItStaysOff)
{
	StartPrograms();
	RunUntil(12, 0);
	SetPump(false);     // no heater change, no cooldown
	RunUntil(12, 30);
	BOOST_CHECK(Status::SwitchedOff == keeper->CurrentStatus());
	BOOST_CHECK(dispatcher->pump_commands.empty());
}

BOOST_AUTO_TEST_CASE(AllOffDuringHeating_ThePumpStaysOff)
{
	StartPrograms();
	RunUntil(12, 0);
	SetHeater(pool_heat, HeaterStatuses::Off);
	Run(5min);
	SetPump(false);
	Run(10min);
	BOOST_CHECK(Status::SwitchedOff == keeper->CurrentStatus());
	BOOST_CHECK(dispatcher->pump_commands.empty());
}

BOOST_AUTO_TEST_CASE(TheAppSwitchedThePumpOff_ItStaysOffEvenDuringACooldown)
{
	StartPrograms();
	RunUntil(12, 27);
	SetHeater(pool_heat, HeaterStatuses::Enabled);
	RunUntil(12, 30);
	hub->NoteFilterPumpCommandedOff(steady_now);
	RunUntil(12, 32);
	SetPump(false);
	Run(10min);
	BOOST_CHECK(Status::SwitchedOff == keeper->CurrentStatus());
	BOOST_CHECK(dispatcher->pump_commands.empty());
}

// Somebody can switch the pump on again at the panel during the cooldown. The next stop is then by the panel.
BOOST_AUTO_TEST_CASE(AStopLongAfterACommand_IsByThePanel)
{
	StartPrograms();
	RunUntil(11, 30);
	hub->NoteFilterPumpCommandedOff(steady_now);
	RunUntil(12, 27);
	SetHeater(pool_heat, HeaterStatuses::Enabled);
	RunUntil(12, 32);
	SetPump(false);
	Run(5s);
	RestartPump();
	BOOST_CHECK(Status::Running == keeper->CurrentStatus());
}

BOOST_AUTO_TEST_CASE(ServiceMode_TheAppDoesNotSwitchThePump)
{
	StopAtTemperature();
	hub->Mode(EquipmentMode::Service);
	Run(10min);
	hub->Mode(EquipmentMode::Normal);
	Run(10min);
	BOOST_CHECK(dispatcher->pump_commands.empty());
}

BOOST_AUTO_TEST_CASE(ThePumpDoesNotStayOn_TheAppStopsAfterSomeCommands)
{
	StopAtTemperature();
	Run(1h);
	BOOST_CHECK_EQUAL(dispatcher->pump_commands.size(), static_cast<std::size_t>(FiltrationKeeper::MAX_COMMANDS_PER_RUN));
	BOOST_CHECK(Status::GaveUp == keeper->CurrentStatus());
	BOOST_CHECK_EQUAL(keeper->Restarts(), 0);
}

BOOST_AUTO_TEST_CASE(ABusyPanel_TheAppTriesAgain)
{
	StopAtTemperature();
	dispatcher->result = Interfaces::ICommandDispatcher::CommandResult::Busy;
	Run(2min);
	BOOST_CHECK_GT(dispatcher->pump_commands.size(), static_cast<std::size_t>(FiltrationKeeper::MAX_COMMANDS_PER_RUN));
	BOOST_CHECK(Status::Restarting == keeper->CurrentStatus());
}

BOOST_AUTO_TEST_CASE(NoRun_TheAppDoesNothing)
{
	// Not marked by the user.
	BOOST_REQUIRE(service->SetFiltrationRun(pump_program, false));
	StopAtTemperature();
	Run(5min);
	BOOST_CHECK(Status::Idle == keeper->CurrentStatus());

	// Marked, but the panel has another group of programs active.
	BOOST_REQUIRE(service->SetFiltrationRun(pump_program, true));
	store->Replace(ControllerScheduleStatus::Available, {}, "B");
	Run(5min);
	BOOST_CHECK(Status::Idle == keeper->CurrentStatus());
	BOOST_CHECK(dispatcher->pump_commands.empty());
}

BOOST_AUTO_TEST_CASE(TheAppNeverStartsTheRun)
{
	SetHeater(solar_heat, HeaterStatuses::Enabled);
	RunUntil(12, 0);    // the pump was off all the time
	BOOST_CHECK(Status::Running == keeper->CurrentStatus());
	BOOST_CHECK(dispatcher->pump_commands.empty());
}

BOOST_AUTO_TEST_CASE(ANewReadOfThePrograms_KeepsTheRun)
{
	StopAtTemperature();
	RestartPump();
	const auto programs = store->List();
	store->Replace(ControllerScheduleStatus::Available, {}, "A");
	Run(1min);
	BOOST_CHECK(Status::Idle == keeper->CurrentStatus());
	store->Replace(ControllerScheduleStatus::Available, programs, "A");
	Run(1min);
	BOOST_CHECK(Status::Running == keeper->CurrentStatus());
	BOOST_CHECK_EQUAL(keeper->Restarts(), 1);
	BOOST_CHECK_EQUAL(dispatcher->pump_commands.size(), 1U);
}

BOOST_AUTO_TEST_CASE(OvernightProgram_IsActiveAfterMidnight)
{
	const auto overnight = Program(pump_program.target, 22, 4);
	store->Replace(ControllerScheduleStatus::Available, { overnight }, "A");
	BOOST_REQUIRE(service->SetFiltrationRun(overnight, true));

	now = FromLocal(2026, 1, 7, 2, 0);
	Run(5s);
	BOOST_CHECK(Status::Running == keeper->CurrentStatus());
	now = FromLocal(2026, 1, 7, 5, 0);
	Run(5s);
	BOOST_CHECK(Status::Idle == keeper->CurrentStatus());
}

BOOST_AUTO_TEST_CASE(Marks_AreInTheSchedulesFile)
{
	SchedulerService after_restart(io, *this, settings);
	after_restart.Start();
	BOOST_CHECK(after_restart.IsFiltrationRun(pump_program));
	BOOST_CHECK(!after_restart.IsFiltrationRun(Program(pump_program.target, 11, 16)));
	BOOST_CHECK(after_restart.List().empty());
}

BOOST_AUTO_TEST_SUITE_END()
