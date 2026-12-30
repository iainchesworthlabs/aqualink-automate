#include <chrono>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <memory>
#include <string>
#include <system_error>
#include <vector>

#include <boost/test/unit_test.hpp>

#include <boost/asio/io_context.hpp>
#include <boost/uuid/uuid.hpp>
#include <nlohmann/json.hpp>

#include "interfaces/icommanddispatcher.h"
#include "kernel/auxillary_devices/stable_id.h"
#include "kernel/data_hub.h"
#include "options/options_scheduling_options.h"
#include "scheduling/schedule.h"
#include "scheduling/scheduler_service.h"

#include "support/unit_test_hublocatorinjector.h"

using namespace AqualinkAutomate;
using namespace AqualinkAutomate::Scheduling;
using namespace std::chrono_literals;

//=============================================================================
// What a schedule does when the command is NOT simply accepted: the busy retry
// window and what ends it, suppression outside normal mode, the recorded
// last_result, and preservation of file content this version cannot read.
//=============================================================================

namespace
{
	// Answers every command with `answer` and records the button commands.
	struct ScriptedDispatcher : Interfaces::ICommandDispatcher
	{
		CommandResult answer{ CommandResult::Success };
		std::vector<DeviceAction> buttons;      // sent by label
		std::vector<boost::uuids::uuid> ids;    // sent by id
		int setpoints{ 0 };

		CommandResult ToggleByUuid(const boost::uuids::uuid&) override { return answer; }
		CommandResult ToggleByLabel(const std::string&) override { return answer; }
		CommandResult CommandByUuid(const boost::uuids::uuid& id, DeviceAction) override { ids.push_back(id); return answer; }
		CommandResult CommandByLabel(const std::string&, DeviceAction a) override { buttons.push_back(a); return answer; }
		CommandResult SetPoolSetpoint(uint8_t) override { ++setpoints; return answer; }
		CommandResult SetSpaSetpoint(uint8_t) override { ++setpoints; return answer; }
		CommandResult SetChlorinatorPercentage(std::uint8_t, Kernel::BodyOfWaterIds) override { return answer; }
		CommandResult SetChlorinatorBoost(bool) override { return answer; }
		CommandResult SetCirculationMode(Kernel::CirculationModes) override { return answer; }
		CommandResult SetHeaterMode(Kernel::BodyOfWaterIds, bool) override { return answer; }
		CommandResult SelectIAQPageButton(uint8_t) override { return answer; }
		CommandResult CreateControllerProgram(const Scheduling::ControllerSchedule&) override { return answer; }
		CommandResult DeleteControllerProgram(const Scheduling::ControllerSchedule&) override { return answer; }
		CommandResult EditControllerProgram(const Scheduling::ControllerSchedule&, const Scheduling::ControllerSchedule&) override { return answer; }
		CommandResult ReadControllerPrograms() override { return answer; }
		bool HasControllerProgramSource() const override { return true; }
	};

	using CommandResult = Interfaces::ICommandDispatcher::CommandResult;
	using DeviceAction = Interfaces::ICommandDispatcher::DeviceAction;
}
// anonymous namespace

struct SchedulerResultsFixture : Test::HubLocatorInjector
{
	SchedulerResultsFixture()
	{
		this->Register<Interfaces::ICommandDispatcher>(mock);

		static int counter = 0;
		settings.schedules_file = (std::filesystem::temp_directory_path() / ("aqualink_sched_results_" + std::to_string(++counter) + ".json")).string();
		RemoveFiles();
	}

	~SchedulerResultsFixture() { RemoveFiles(); }

	void RemoveFiles() const
	{
		std::error_code ec;
		for (const auto* suffix : { "", ".tmp", ".damaged" })
		{
			std::filesystem::remove(settings.schedules_file + suffix, ec);
		}
	}

	void WriteFile(const std::string& content) const
	{
		std::ofstream out(settings.schedules_file, std::ios::binary | std::ios::trunc);
		out << content;
	}

	static std::string ReadFile(const std::string& path)
	{
		std::ifstream in(path, std::ios::binary);
		return std::string{ std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>() };
	}

	std::unique_ptr<SchedulerService> MakeService()
	{
		auto service = std::make_unique<SchedulerService>(io, *this, settings);
		service->SetClock([this] { return now; });
		return service;
	}

	// A daily schedule due `offset` after the current minute.
	Schedule DueIn(std::chrono::minutes offset, Action action) const
	{
		const auto lm = SchedulerService::DecomposeLocal(now + offset);
		Schedule s;
		s.name = "test";
		s.days_of_week = 0x7F;
		s.hour = lm.hour;
		s.minute = lm.minute;
		s.action = std::move(action);
		return s;
	}

	static RunStatus StatusOf(const SchedulerService& service, const Schedule& schedule)
	{
		const auto result = service.LastResult(schedule.uuid);
		BOOST_REQUIRE(result.has_value());
		return result->status;
	}

	boost::asio::io_context io;
	std::shared_ptr<ScriptedDispatcher> mock{ std::make_shared<ScriptedDispatcher>() };
	Options::Scheduling::SchedulingSettings settings;
	std::chrono::system_clock::time_point now{ std::chrono::system_clock::now() };
	const Action pump_on{ ActionType::ButtonOn, "Pool Pump", 0 };
	const Action pump_off{ ActionType::ButtonOff, "Pool Pump", 0 };
};

BOOST_FIXTURE_TEST_SUITE(TestSuite_SchedulerServiceResults, SchedulerResultsFixture)

// -----------------------------------------------------------------------------
// Busy retry
// -----------------------------------------------------------------------------

BOOST_AUTO_TEST_CASE(Busy_IsRetriedUntilAccepted_ThenNotSentAgain)
{
	auto service = MakeService();
	const auto schedule = service->Create(DueIn(0min, pump_on));

	mock->answer = CommandResult::Busy;
	service->Tick();
	BOOST_CHECK_EQUAL(mock->buttons.size(), 1u);
	BOOST_CHECK(RunStatus::Retrying == StatusOf(*service, schedule));

	now += 90s;   // well past the scheduled minute
	mock->answer = CommandResult::Success;
	service->Tick();
	BOOST_CHECK_EQUAL(mock->buttons.size(), 2u);
	BOOST_CHECK(RunStatus::Accepted == StatusOf(*service, schedule));

	now += 5s;
	service->Tick();
	BOOST_CHECK_EQUAL(mock->buttons.size(), 2u);
}

BOOST_AUTO_TEST_CASE(Busy_GivesUpWhenTheWindowHasElapsed)
{
	auto service = MakeService();
	const auto schedule = service->Create(DueIn(0min, pump_on));

	mock->answer = CommandResult::Busy;
	service->Tick();

	now += SchedulerService::BUSY_RETRY_WINDOW;
	service->Tick();
	BOOST_CHECK_EQUAL(mock->buttons.size(), 2u);
	BOOST_CHECK(RunStatus::Busy == StatusOf(*service, schedule));

	mock->answer = CommandResult::Success;
	now += 30s;
	service->Tick();
	BOOST_CHECK_EQUAL(mock->buttons.size(), 2u);
}

BOOST_AUTO_TEST_CASE(Busy_LaterScheduleForTheSameEquipmentWins)
{
	auto service = MakeService();
	const auto on = service->Create(DueIn(0min, pump_on));
	const auto off = service->Create(DueIn(2min, pump_off));

	mock->answer = CommandResult::Busy;
	service->Tick();   // ON is waiting

	now += 2min;
	service->Tick();   // ON retried (busy), then OFF comes due and replaces it
	BOOST_CHECK(RunStatus::Superseded == StatusOf(*service, on));

	mock->answer = CommandResult::Success;
	mock->buttons.clear();
	now += 5s;
	service->Tick();
	BOOST_REQUIRE_EQUAL(mock->buttons.size(), 1u);
	BOOST_CHECK(DeviceAction::Off == mock->buttons.front());
	BOOST_CHECK(RunStatus::Accepted == StatusOf(*service, off));
}

BOOST_AUTO_TEST_CASE(Busy_LaterScheduleForOtherEquipmentLeavesTheRetryAlone)
{
	auto service = MakeService();
	const auto on = service->Create(DueIn(0min, pump_on));
	service->Create(DueIn(2min, Action{ ActionType::PoolSetpoint, "", 80 }));

	mock->answer = CommandResult::Busy;
	service->Tick();
	now += 2min;
	service->Tick();
	BOOST_CHECK(RunStatus::Retrying == StatusOf(*service, on));
}

BOOST_AUTO_TEST_CASE(Busy_EditingOrDeletingCancelsTheRetry)
{
	auto service = MakeService();
	auto edited = service->Create(DueIn(0min, pump_on));
	const auto deleted = service->Create(DueIn(0min, Action{ ActionType::ButtonOn, "Spa Pump", 0 }));

	mock->answer = CommandResult::Busy;
	service->Tick();
	BOOST_CHECK_EQUAL(mock->buttons.size(), 2u);

	edited.enabled = false;
	BOOST_CHECK(service->Replace(edited.uuid, edited));
	BOOST_CHECK(service->Remove(deleted.uuid));
	BOOST_CHECK(!service->LastResult(edited.uuid).has_value());
	BOOST_CHECK(!service->LastResult(deleted.uuid).has_value());

	now += 5s;
	service->Tick();
	BOOST_CHECK_EQUAL(mock->buttons.size(), 2u);
}

// -----------------------------------------------------------------------------
// Suppression and refusal
// -----------------------------------------------------------------------------

BOOST_AUTO_TEST_CASE(TimeOutMode_SuppressesFiring)
{
	auto service = MakeService();
	const auto schedule = service->Create(DueIn(0min, pump_on));

	Find<Kernel::DataHub>()->Mode(Kernel::EquipmentMode::TimeOut);
	service->Tick();
	BOOST_CHECK(mock->buttons.empty());
	BOOST_CHECK(RunStatus::Suppressed == StatusOf(*service, schedule));
}

BOOST_AUTO_TEST_CASE(LeavingNormalMode_CancelsAWaitingRetry)
{
	auto service = MakeService();
	const auto schedule = service->Create(DueIn(0min, pump_on));

	mock->answer = CommandResult::Busy;
	service->Tick();

	Find<Kernel::DataHub>()->Mode(Kernel::EquipmentMode::Service);
	now += 65s;
	service->Tick();
	BOOST_CHECK(RunStatus::Suppressed == StatusOf(*service, schedule));

	// Returning to normal mode must not start the equipment by itself.
	Find<Kernel::DataHub>()->Mode(Kernel::EquipmentMode::Normal);
	mock->answer = CommandResult::Success;
	now += 5s;
	service->Tick();
	BOOST_CHECK_EQUAL(mock->buttons.size(), 1u);
}

BOOST_AUTO_TEST_CASE(Refusal_IsRecordedWithItsReason_AndNotRetried)
{
	auto service = MakeService();
	const auto schedule = service->Create(DueIn(0min, pump_on));

	mock->answer = CommandResult::DeviceNotFound;
	service->Tick();
	now += 5s;
	service->Tick();

	BOOST_CHECK_EQUAL(mock->buttons.size(), 1u);
	BOOST_CHECK(RunStatus::Failed == StatusOf(*service, schedule));

	const auto described = service->Describe(schedule);
	BOOST_CHECK_EQUAL(described["last_result"]["status"].get<std::string>(), "failed");
	BOOST_CHECK_EQUAL(described["last_result"]["reason"].get<std::string>(), "device_not_found");
	BOOST_CHECK_EQUAL(described["last_result"]["at"].get<std::int64_t>(), std::chrono::system_clock::to_time_t(now - 5s));
}

// -----------------------------------------------------------------------------
// Persistence
// -----------------------------------------------------------------------------

BOOST_AUTO_TEST_CASE(LastResult_SurvivesARestart)
{
	std::string uuid;
	{
		auto service = MakeService();
		const auto schedule = service->Create(DueIn(0min, pump_on));
		uuid = schedule.uuid;
		BOOST_CHECK(!service->Describe(schedule).contains("last_result"));
		service->Tick();
	}

	auto reloaded = MakeService();
	reloaded->Start();
	BOOST_REQUIRE(reloaded->LastResult(uuid).has_value());
	BOOST_CHECK(RunStatus::Accepted == reloaded->LastResult(uuid)->status);
}

BOOST_AUTO_TEST_CASE(UnreadableEntry_IsWrittenBackUnchanged)
{
	WriteFile(R"([
		{ "uuid": "ok", "name": "ok", "days_of_week": 1, "time_local": "06:30", "action": { "type": "button_on", "target": "Pump" } },
		{ "uuid": "from-the-future", "name": "new kind", "trigger": { "type": "moon_phase" } }
	])");

	auto service = MakeService();
	service->Start();
	BOOST_CHECK_EQUAL(service->List().size(), 1u);
	BOOST_CHECK(service->Remove("ok"));   // forces a save

	const auto saved = nlohmann::json::parse(ReadFile(settings.schedules_file));
	BOOST_REQUIRE_EQUAL(saved.size(), 1u);
	BOOST_CHECK_EQUAL(saved[0]["uuid"].get<std::string>(), "from-the-future");
	BOOST_CHECK_EQUAL(saved[0]["trigger"]["type"].get<std::string>(), "moon_phase");
}

BOOST_AUTO_TEST_CASE(UnreadableFile_IsCopiedAsideBeforeItCanBeOverwritten)
{
	const std::string damaged{ R"([ { "name": "half a fi)" };
	WriteFile(damaged);

	auto service = MakeService();
	service->Start();
	service->Create(DueIn(1min, pump_on));

	BOOST_CHECK_EQUAL(ReadFile(settings.schedules_file + ".damaged"), damaged);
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

BOOST_AUTO_TEST_CASE(ButtonAction_WithAnId_IsSentById_AndShowsThePresentLabel)
{
	auto data_hub = Find<Kernel::DataHub>();
	AddAux(*data_hub, "Aux2", "Swim Jet");
	const auto right = AddAux(*data_hub, "Aux3", "Swim Jet");

	auto service = MakeService();
	const auto created = service->Create(DueIn(0min, { .type = ActionType::ButtonOn, .target = "Swim Jet", .target_id = right->Id() }));
	service->Tick();
	BOOST_REQUIRE_EQUAL(mock->ids.size(), 1u);
	BOOST_CHECK(right->Id() == mock->ids.front());
	BOOST_CHECK(mock->buttons.empty());

	right->AuxillaryTraits.Set(Kernel::AuxillaryTraitsTypes::LabelTrait{}, std::string{ "Swim Jet Right" });
	BOOST_CHECK_EQUAL(service->Get(created.uuid)->action.target, "Swim Jet Right");
}

BOOST_AUTO_TEST_CASE(OlderSchedule_GetsAnId_OnlyLaterAndOnlyForAUniqueLabel)
{
	auto data_hub = Find<Kernel::DataHub>();
	const auto light = AddAux(*data_hub, "Aux5", "Pool Light");
	const auto left = AddAux(*data_hub, "Aux2", "Swim Jet");

	auto service = MakeService();
	const auto light_schedule = service->Create(DueIn(300min, { .type = ActionType::ButtonOn, .target = "Pool Light" }));
	const auto jet_schedule = service->Create(DueIn(300min, { .type = ActionType::ButtonOn, .target = "Swim Jet" }));

	// The panel has not listed the second jet yet, so the label only looks unique.
	service->Tick();
	BOOST_CHECK(!service->Get(jet_schedule.uuid)->action.target_id.has_value());

	AddAux(*data_hub, "Aux3", "Swim Jet");
	now += SchedulerService::EQUIPMENT_SETTLE_TIME;
	service->Tick();
	BOOST_CHECK(light->Id() == service->Get(light_schedule.uuid)->action.target_id);
	BOOST_CHECK(!service->Get(jet_schedule.uuid)->action.target_id.has_value());
	BOOST_CHECK(ReadFile(settings.schedules_file).contains("target_id"));
}

BOOST_AUTO_TEST_CASE(ButtonAction_RefusedForASharedName_GivesTheReason)
{
	mock->answer = CommandResult::AmbiguousName;
	auto service = MakeService();
	const auto created = service->Create(DueIn(0min, { .type = ActionType::ButtonOn, .target = "Swim Jet" }));
	service->Tick();
	BOOST_CHECK(RunStatus::Failed == StatusOf(*service, created));
	BOOST_CHECK_EQUAL(service->LastResult(created.uuid)->reason, "ambiguous_name");
}

BOOST_AUTO_TEST_CASE(ButtonAction_IdInJson_IsKeptAndChecked)
{
	nlohmann::json json{ { "name", "jet" }, { "days_of_week", 1 }, { "time_local", "08:00" },
		{ "action", { { "type", "button_on" }, { "target", "Swim Jet" }, { "target_id", "550e8400-e29b-41d4-a716-446655440000" } } } };
	std::string error;
	const auto schedule = FromJson(json, error);
	BOOST_REQUIRE(schedule.has_value());
	BOOST_CHECK(ToJson(*schedule)["action"] == json["action"]);

	json["action"]["target_id"] = "Aux3";
	BOOST_CHECK(!FromJson(json, error).has_value());
}

BOOST_AUTO_TEST_SUITE_END()
