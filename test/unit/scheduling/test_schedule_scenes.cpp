#include <chrono>
#include <cstdint>
#include <filesystem>
#include <format>
#include <map>
#include <memory>
#include <string>
#include <system_error>
#include <vector>

#include <boost/test/unit_test.hpp>

#include <boost/asio/io_context.hpp>
#include <boost/uuid/uuid.hpp>
#include <magic_enum/magic_enum.hpp>
#include <nlohmann/json.hpp>

#include "auth/entitlement.h"
#include "auth/subject.h"
#include "interfaces/icommanddispatcher.h"
#include "kernel/data_hub.h"
#include "kernel/temperature.h"
#include "options/options_scheduling_options.h"
#include "scheduling/promotion_constraints.h"
#include "scheduling/schedule.h"
#include "scheduling/schedule_authorization.h"
#include "scheduling/scheduler_service.h"

#include "support/unit_test_hublocatorinjector.h"

using namespace AqualinkAutomate;
using namespace AqualinkAutomate::Scheduling;
using namespace std::chrono_literals;

//=============================================================================
// Scenes (several actions in order) and the heater and chlorinator actions.
//=============================================================================

namespace
{
	// Records each command as text.  A command in `replies` returns that result.
	struct RecordingDispatcher : Interfaces::ICommandDispatcher
	{
		std::vector<std::string> sent;
		std::map<std::string, CommandResult> replies;

		CommandResult Record(std::string command)
		{
			sent.push_back(command);
			const auto reply = replies.find(command);
			return (reply == replies.end()) ? CommandResult::Success : reply->second;
		}

		CommandResult ToggleByUuid(const boost::uuids::uuid&) override { return Record("toggle"); }
		CommandResult ToggleByLabel(const std::string& label) override { return Record("toggle " + label); }
		CommandResult CommandByUuid(const boost::uuids::uuid&, DeviceAction) override { return Record("uuid"); }
		CommandResult CommandByLabel(const std::string& label, DeviceAction action) override { return Record(std::format("{} {}", label, magic_enum::enum_name(action))); }
		CommandResult SetPoolSetpoint(uint8_t value) override { return Record(std::format("pool setpoint {}", value)); }
		CommandResult SetSpaSetpoint(uint8_t value) override { return Record(std::format("spa setpoint {}", value)); }
		CommandResult SetChlorinatorPercentage(std::uint8_t value, Kernel::BodyOfWaterIds body) override { return Record(std::format("{} chlorinator {}", magic_enum::enum_name(body), value)); }
		CommandResult SetChlorinatorBoost(bool enable) override { return Record(std::format("boost {}", enable)); }
		CommandResult SetCirculationMode(Kernel::CirculationModes mode) override { return Record(std::format("circulation {}", magic_enum::enum_name(mode))); }
		CommandResult SetHeaterMode(Kernel::BodyOfWaterIds body, bool enable) override { return Record(std::format("{} heater {}", magic_enum::enum_name(body), enable)); }
		CommandResult SelectIAQPageButton(uint8_t) override { return Record("iaq"); }
		CommandResult CreateControllerProgram(const Scheduling::ControllerSchedule&) override { return Record("create"); }
		CommandResult DeleteControllerProgram(const Scheduling::ControllerSchedule&) override { return Record("delete"); }
		CommandResult EditControllerProgram(const Scheduling::ControllerSchedule&, const Scheduling::ControllerSchedule&) override { return Record("edit"); }
		CommandResult ReadControllerPrograms() override { return Record("read"); }
		bool HasControllerProgramSource() const override { return true; }
	};

	using CommandResult = Interfaces::ICommandDispatcher::CommandResult;

	const Action SPA_MODE{ ActionType::CirculationMode, "Spa", 0 };
	const Action SPA_TO_38{ ActionType::SpaSetpoint, "", 38 };
	const Action SPA_HEATER_ON{ ActionType::HeaterOn, "spa", 0 };
}
// anonymous namespace

struct SceneFixture : Test::HubLocatorInjector
{
	SceneFixture()
	{
		this->Register<Interfaces::ICommandDispatcher>(mock);
		static int counter = 0;
		settings.schedules_file = (std::filesystem::temp_directory_path() / ("aqualink_sched_scenes_" + std::to_string(++counter) + ".json")).string();
		RemoveFiles();
		service = std::make_unique<SchedulerService>(io, *this, settings);
		service->SetClock([this] { return now; });
	}

	~SceneFixture() { RemoveFiles(); }

	void RemoveFiles() const
	{
		std::error_code ec;
		std::filesystem::remove(settings.schedules_file, ec);
		std::filesystem::remove(settings.schedules_file + ".tmp", ec);
	}

	Schedule DueNow(std::vector<Action> actions) const
	{
		const auto lm = SchedulerService::DecomposeLocal(now);
		Schedule s;
		s.name = "scene";
		s.days_of_week = static_cast<std::uint8_t>(1u << lm.weekday);
		s.hour = lm.hour;
		s.minute = lm.minute;
		s.action = actions.front();
		s.further_actions.assign(actions.begin() + 1, actions.end());
		return s;
	}

	void Retry(std::chrono::system_clock::duration later = SchedulerService::BUSY_RETRY_INTERVAL)
	{
		now += later;
		service->Tick();
	}

	boost::asio::io_context io;
	std::shared_ptr<RecordingDispatcher> mock{ std::make_shared<RecordingDispatcher>() };
	Options::Scheduling::SchedulingSettings settings;
	std::unique_ptr<SchedulerService> service;
	std::chrono::system_clock::time_point now{ std::chrono::sys_days{ std::chrono::year{ 2026 } / 12 / 24 } + 2h };
};

BOOST_FIXTURE_TEST_SUITE(TestSuite_ScheduleScenes, SceneFixture)

BOOST_AUTO_TEST_CASE(Json_Scene_RoundTrips_WithoutASingleAction)
{
	const auto original = nlohmann::json::parse(R"({ "uuid": "u", "name": "n", "enabled": true, "days_of_week": 1, "time_local": "18:00",
		"actions": [
			{ "type": "circulation_mode", "target": "Spa" }, { "type": "spa_setpoint", "value": 38 },
			{ "type": "heater_on", "target": "spa" }, { "type": "heater_off", "target": "solar" },
			{ "type": "chlorinator_boost_on" }, { "type": "chlorinator_boost_off" }, { "type": "spa_chlorinator_percent", "value": 20 } ] })");

	std::string error;
	const auto schedule = FromJson(original, error);
	BOOST_REQUIRE_MESSAGE(schedule.has_value(), error);
	BOOST_CHECK_EQUAL(ToJson(*schedule), original);
}

BOOST_AUTO_TEST_CASE(Json_InvalidActions_AreRejected)
{
	const auto parse = [](const char* key, const nlohmann::json& value)
	{
		nlohmann::json json{ { "days_of_week", 1 }, { "time_local", "18:00" } };
		json[key] = value;
		std::string error;
		return FromJson(json, error).has_value();
	};

	const nlohmann::json good{ { "type", "chlorinator_boost_on" } };
	BOOST_CHECK(parse("actions", nlohmann::json::array({ good })));
	BOOST_CHECK(!parse("actions", nlohmann::json::array()));
	BOOST_CHECK(!parse("actions", good));
	BOOST_CHECK(!parse("actions", nlohmann::json::array({ good, 7 })));
	BOOST_CHECK(!parse("actions", nlohmann::json(std::vector<nlohmann::json>(MAX_ACTIONS + 1, good))));
	BOOST_CHECK(!parse("action", { { "type", "heater_on" } }));
	BOOST_CHECK(!parse("action", { { "type", "heater_on" }, { "target", "patio" } }));
	BOOST_CHECK(!parse("action", { { "type", "spa_chlorinator_percent" }, { "value", 101 } }));
}

BOOST_AUTO_TEST_CASE(NewActions_SendTheMatchingCommand)
{
	service->Create(DueNow({ { ActionType::HeaterOn, "pool", 0 }, { ActionType::HeaterOff, "spa", 0 }, { ActionType::HeaterOn, "solar", 0 },
		{ ActionType::ChlorinatorBoostOn, "", 0 }, { ActionType::ChlorinatorBoostOff, "", 0 },
		{ ActionType::ChlorinatorPercent, "", 40 }, { ActionType::SpaChlorinatorPercent, "", 20 } }));
	service->Tick();

	const std::vector<std::string> expected{ "Pool heater true", "Spa heater false", "Shared heater true", "boost true", "boost false", "Pool chlorinator 40", "Spa chlorinator 20" };
	BOOST_CHECK_EQUAL_COLLECTIONS(mock->sent.begin(), mock->sent.end(), expected.begin(), expected.end());
}

BOOST_AUTO_TEST_CASE(Scene_ContinuesFromTheBusyAction)
{
	const auto scene = service->Create(DueNow({ SPA_MODE, SPA_TO_38, SPA_HEATER_ON }));
	mock->replies["spa setpoint 38"] = CommandResult::Busy;
	service->Tick();

	BOOST_CHECK(RunStatus::Retrying == service->LastResult(scene.uuid)->status);
	BOOST_CHECK_EQUAL(service->LastResult(scene.uuid)->action, 2u);

	mock->replies.clear();
	Retry();
	const std::vector<std::string> expected{ "circulation Spa", "spa setpoint 38", "spa setpoint 38", "Spa heater true" };
	BOOST_CHECK_EQUAL_COLLECTIONS(mock->sent.begin(), mock->sent.end(), expected.begin(), expected.end());
	BOOST_CHECK(RunStatus::Accepted == service->LastResult(scene.uuid)->status);
	BOOST_CHECK_EQUAL(service->LastResult(scene.uuid)->action, 0u);
}

BOOST_AUTO_TEST_CASE(Scene_StopsAtTheFirstFailure)
{
	const auto scene = service->Create(DueNow({ SPA_MODE, SPA_TO_38, SPA_HEATER_ON }));
	mock->replies["spa setpoint 38"] = CommandResult::NoSerialAdapter;
	service->Tick();
	Retry();

	BOOST_CHECK_EQUAL(mock->sent.size(), 2u);
	const auto result = service->LastResult(scene.uuid);
	BOOST_CHECK(RunStatus::Failed == result->status);
	BOOST_CHECK_EQUAL(result->action, 2u);
	BOOST_CHECK_EQUAL(ToJson(*result)["action"].get<int>(), 2);
	BOOST_CHECK(RunResultFromJson(ToJson(*result)) == result);
}

BOOST_AUTO_TEST_CASE(Scene_EachActionGetsTheFullRetryWindow_ThenTheSceneStops)
{
	const auto scene = service->Create(DueNow({ SPA_MODE, SPA_HEATER_ON }));
	mock->replies["circulation Spa"] = CommandResult::Busy;
	mock->replies["Spa heater true"] = CommandResult::Busy;
	service->Tick();

	mock->replies.erase("circulation Spa");
	Retry(4min);
	Retry(4min);
	BOOST_CHECK(RunStatus::Retrying == service->LastResult(scene.uuid)->status);
	Retry(1min);
	BOOST_CHECK(RunStatus::Busy == service->LastResult(scene.uuid)->status);
	BOOST_CHECK_EQUAL(service->LastResult(scene.uuid)->action, 2u);
}

BOOST_AUTO_TEST_CASE(Scene_IsReplacedOnlyByACommandForWhatIsLeftToDo)
{
	auto scene = service->Create(DueNow({ SPA_TO_38, SPA_HEATER_ON }));
	mock->replies["Spa heater true"] = CommandResult::Busy;
	service->Tick();

	// The setpoint has been sent already, so a new setpoint does not conflict.
	now += 1min;
	service->Create(DueNow({ { ActionType::SpaSetpoint, "", 30 } }));
	service->Tick();
	BOOST_CHECK(RunStatus::Retrying == service->LastResult(scene.uuid)->status);

	now += 1min;
	service->Create(DueNow({ { ActionType::HeaterOff, "spa", 0 } }));
	service->Tick();
	BOOST_CHECK(RunStatus::Superseded == service->LastResult(scene.uuid)->status);

	mock->sent.clear();
	Retry();
	BOOST_CHECK(mock->sent.empty());
}

BOOST_AUTO_TEST_CASE(Scene_ThatHasStarted_DoesNotCheckItsConditionsAgain)
{
	const auto hub = Find<Kernel::DataHub>();
	hub->AirTemp(Kernel::Temperature::ConvertToTemperatureInCelsius(25.0));
	auto schedule = DueNow({ SPA_MODE, SPA_HEATER_ON });
	schedule.conditions = { Condition{ Reading::AirTemp, Comparison::Above, 20.0, Kernel::TemperatureUnits::Celsius } };
	const auto scene = service->Create(schedule);
	mock->replies["Spa heater true"] = CommandResult::Busy;
	service->Tick();

	hub->AirTemp(Kernel::Temperature::ConvertToTemperatureInCelsius(15.0));
	mock->replies.clear();
	Retry();
	BOOST_CHECK(RunStatus::Accepted == service->LastResult(scene.uuid)->status);
}

BOOST_AUTO_TEST_CASE(Scene_StopsWhenThePanelLeavesNormalMode)
{
	const auto scene = service->Create(DueNow({ SPA_MODE, SPA_HEATER_ON }));
	mock->replies["Spa heater true"] = CommandResult::Busy;
	service->Tick();
	const auto sent = mock->sent.size();

	Find<Kernel::DataHub>()->Mode = Kernel::EquipmentMode::Service;
	Retry();
	BOOST_CHECK_EQUAL(mock->sent.size(), sent);
	BOOST_CHECK(RunStatus::Suppressed == service->LastResult(scene.uuid)->status);
}

BOOST_AUTO_TEST_CASE(Authorisation_ChecksEveryAction_AndHeatersNeedTheHeaterEntitlement)
{
	const auto subject_with = [](std::initializer_list<const char*> entitlements)
	{
		Auth::Subject subject;
		subject.Id = "test-subject";
		subject.Authenticated = true;
		subject.Provider = Auth::SubjectProvider::Local;
		for (const auto* text : entitlements) { subject.Entitlements.Add(*Auth::Entitlement::Parse(text)); }
		return subject;
	};
	const auto hub = Find<Kernel::DataHub>();
	const auto scene = DueNow({ SPA_TO_38, SPA_HEATER_ON });

	std::string error;
	BOOST_CHECK(!AuthorizeScheduleAction(subject_with({ "equipment.control.setpoints" }), scene, *hub, true, error));
	BOOST_CHECK(!AuthorizeScheduleAction(subject_with({ "equipment.control.setpoints", "equipment.control.aux:*" }), scene, *hub, true, error));
	BOOST_CHECK(AuthorizeScheduleAction(subject_with({ "equipment.control.setpoints", "equipment.control.heater" }), scene, *hub, true, error));
}

BOOST_AUTO_TEST_CASE(Promotion_RefusesScenes)
{
	auto on = DueNow({ { ActionType::ButtonOn, "Pump", 0 }, SPA_TO_38 });
	auto off = DueNow({ { ActionType::ButtonOff, "Pump", 0 } });
	off.minute = (on.minute + 30) % 60;

	std::string error;
	BOOST_CHECK(!BuildPromotionCandidate(on, off, error).has_value());
	on.further_actions.clear();
	BOOST_CHECK(BuildPromotionCandidate(on, off, error).has_value());
}

BOOST_AUTO_TEST_SUITE_END()
