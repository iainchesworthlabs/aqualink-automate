#include <chrono>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>
#include <system_error>

#include <boost/test/unit_test.hpp>

#include <boost/asio/io_context.hpp>
#include <boost/uuid/uuid.hpp>
#include <nlohmann/json.hpp>

#include "interfaces/icommanddispatcher.h"
#include "kernel/data_hub.h"
#include "kernel/pool_configurations.h"
#include "kernel/temperature.h"
#include "options/options_scheduling_options.h"
#include "scheduling/condition.h"
#include "scheduling/promotion_constraints.h"
#include "scheduling/schedule.h"
#include "scheduling/scheduler_service.h"
#include "types/units_dimensionless.h"

#include "support/unit_test_hublocatorinjector.h"

using namespace AqualinkAutomate;
using namespace AqualinkAutomate::Scheduling;
using namespace std::chrono_literals;

//=============================================================================
// Conditions ("only if the air is above 18 °C") and threshold triggers ("when the
// air goes above 30 °C").  The property that matters most: with no trustworthy
// reading, nothing is sent.
//=============================================================================

namespace
{
	struct ScriptedDispatcher : Interfaces::ICommandDispatcher
	{
		CommandResult next{ CommandResult::Success };
		int calls{ 0 };

		CommandResult Count() { ++calls; return next; }
		CommandResult ToggleByUuid(const boost::uuids::uuid&) override { return Count(); }
		CommandResult ToggleByLabel(const std::string&) override { return Count(); }
		CommandResult CommandByUuid(const boost::uuids::uuid&, DeviceAction) override { return Count(); }
		CommandResult CommandByLabel(const std::string&, DeviceAction) override { return Count(); }
		CommandResult SetPoolSetpoint(uint8_t) override { return Count(); }
		CommandResult SetSpaSetpoint(uint8_t) override { return Count(); }
		CommandResult SetChlorinatorPercentage(std::uint8_t, Kernel::BodyOfWaterIds) override { return Count(); }
		CommandResult SetChlorinatorBoost(bool) override { return Count(); }
		CommandResult SetCirculationMode(Kernel::CirculationModes) override { return Count(); }
		CommandResult SetHeaterMode(Kernel::BodyOfWaterIds, bool) override { return Count(); }
		CommandResult SelectIAQPageButton(uint8_t) override { return Count(); }
		CommandResult CreateControllerProgram(const Scheduling::ControllerSchedule&) override { return Count(); }
		CommandResult DeleteControllerProgram(const Scheduling::ControllerSchedule&) override { return Count(); }
		CommandResult EditControllerProgram(const Scheduling::ControllerSchedule&, const Scheduling::ControllerSchedule&) override { return Count(); }
		CommandResult ReadControllerPrograms() override { return Count(); }
		bool HasControllerProgramSource() const override { return true; }
	};

	constexpr Condition AIR_ABOVE_30{ Reading::AirTemp, Comparison::Above, 30.0, Kernel::TemperatureUnits::Celsius };
}
// anonymous namespace

struct ConditionFixture : Test::HubLocatorInjector
{
	ConditionFixture() : data_hub(Find<Kernel::DataHub>())
	{
		this->Register<Interfaces::ICommandDispatcher>(mock);
		static int counter = 0;
		settings.schedules_file = (std::filesystem::temp_directory_path() / ("aqualink_sched_conditions_" + std::to_string(++counter) + ".json")).string();
		RemoveFiles();
		service = std::make_unique<SchedulerService>(io, *this, settings);
		service->SetClock([this] { return now; });
	}

	~ConditionFixture() { RemoveFiles(); }

	void RemoveFiles() const
	{
		std::error_code ec;
		std::filesystem::remove(settings.schedules_file, ec);
		std::filesystem::remove(settings.schedules_file + ".tmp", ec);
	}

	void Air(double celsius) const { data_hub->AirTemp(Kernel::Temperature::ConvertToTemperatureInCelsius(celsius)); }

	void AirAndTick(double celsius, std::chrono::minutes later = 1min)
	{
		now += later;
		Air(celsius);
		service->Tick();
	}

	// A weekly schedule that is due now, with one condition.
	Schedule DueNow(const Condition& condition) const
	{
		const auto lm = SchedulerService::DecomposeLocal(now);
		Schedule s;
		s.name = "conditional";
		s.days_of_week = static_cast<std::uint8_t>(1u << lm.weekday);
		s.hour = lm.hour;
		s.minute = lm.minute;
		s.conditions = { condition };
		s.action = Action{ ActionType::ButtonOn, "Pool Light", 0 };
		return s;
	}

	static Schedule WhenAirGoesAbove30(int hold_minutes)
	{
		Schedule s;
		s.name = "threshold";
		s.trigger = TriggerType::Threshold;
		s.threshold = Threshold{ .condition = AIR_ABOVE_30, .margin = 2.0, .hold_minutes = hold_minutes };
		s.action = Action{ ActionType::ButtonOn, "Pool Light", 0 };
		return s;
	}

	std::shared_ptr<Kernel::DataHub> data_hub;
	boost::asio::io_context io;
	std::shared_ptr<ScriptedDispatcher> mock{ std::make_shared<ScriptedDispatcher>() };
	Options::Scheduling::SchedulingSettings settings;
	std::unique_ptr<SchedulerService> service;
	std::chrono::system_clock::time_point now{ std::chrono::sys_days{ std::chrono::year{ 2026 } / 12 / 24 } + 2h };
};

BOOST_FIXTURE_TEST_SUITE(TestSuite_ScheduleConditions, ConditionFixture)

// -----------------------------------------------------------------------------
// JSON
// -----------------------------------------------------------------------------

BOOST_AUTO_TEST_CASE(Json_ConditionsAndThreshold_RoundTrip)
{
	const auto original = nlohmann::json::parse(R"({
		"uuid": "u", "name": "n", "enabled": true,
		"trigger": { "type": "threshold", "reading": "pool_temp", "op": "below", "value": 82.5, "unit": "F", "margin": 2.0, "hold_minutes": 10 },
		"conditions": [ { "reading": "air_temp", "op": "above", "value": 18.0, "unit": "C" }, { "reading": "salt", "op": "above", "value": 2800.0, "unit": "ppm" } ],
		"action": { "type": "button_on", "target": "Pump" } })");

	std::string error;
	const auto schedule = FromJson(original, error);
	BOOST_REQUIRE_MESSAGE(schedule.has_value(), error);
	BOOST_CHECK_EQUAL(ToJson(*schedule), original);
}

BOOST_AUTO_TEST_CASE(Json_WeeklyWithConditions_HasNoTopLevelTime)
{
	// An app version without conditions must reject the entry, not run it regardless.
	const auto json = ToJson(DueNow(AIR_ABOVE_30));
	BOOST_CHECK(!json.contains("time_local"));
	BOOST_CHECK(!json.contains("days_of_week"));

	std::string error;
	const auto schedule = FromJson(json, error);
	BOOST_REQUIRE_MESSAGE(schedule.has_value(), error);
	BOOST_CHECK(TriggerType::Weekly == schedule->trigger);
	BOOST_CHECK_EQUAL(ToJson(*schedule), json);
}

BOOST_AUTO_TEST_CASE(Json_InvalidConditions_AreRejected)
{
	for (const auto* condition : {
		"7", "{}",
		R"({"reading":"wind","op":"above","value":1,"unit":"C"})",
		R"({"reading":"air_temp","op":"equals","value":1,"unit":"C"})",
		R"({"reading":"air_temp","op":"above","value":"1","unit":"C"})",
		R"({"reading":"air_temp","op":"above","value":1})",
		R"({"reading":"air_temp","op":"above","value":1,"unit":"ppm"})",
		R"({"reading":"air_temp","op":"above","value":61,"unit":"C"})",
		R"({"reading":"salt","op":"above","value":3000,"unit":"C"})" })
	{
		BOOST_TEST_CONTEXT(condition)
		{
			std::string error;
			BOOST_CHECK(!ConditionFromJson(nlohmann::json::parse(condition), error).has_value());
			BOOST_CHECK(!error.empty());
		}
	}

	auto json = ToJson(DueNow(AIR_ABOVE_30));
	std::string error;
	json["conditions"] = "none";
	BOOST_CHECK(!FromJson(json, error).has_value());

	for (const auto& [key, value] : { std::pair{ "margin", 0 }, std::pair{ "margin", 21 }, std::pair{ "hold_minutes", -1 }, std::pair{ "hold_minutes", 1441 } })
	{
		json = ToJson(WhenAirGoesAbove30(0));
		json["trigger"][key] = value;
		BOOST_CHECK(!FromJson(json, error).has_value());
	}
}

// -----------------------------------------------------------------------------
// Readings
// -----------------------------------------------------------------------------

BOOST_AUTO_TEST_CASE(Reading_IsUnavailable_WhenMissingStaleOrInactive)
{
	BOOST_CHECK(!CurrentReading(AIR_ABOVE_30, *data_hub).has_value());

	Air(25.0);
	BOOST_REQUIRE(CurrentReading(AIR_ABOVE_30, *data_hub).has_value());
	BOOST_CHECK_CLOSE(*CurrentReading(AIR_ABOVE_30, *data_hub), 25.0, 0.01);

	auto in_fahrenheit = AIR_ABOVE_30;
	in_fahrenheit.unit = Kernel::TemperatureUnits::Fahrenheit;
	BOOST_CHECK_CLOSE(*CurrentReading(in_fahrenheit, *data_hub), 77.0, 0.01);

	data_hub->TemperatureStalenessThreshold = std::chrono::seconds(-1);
	BOOST_CHECK(!CurrentReading(AIR_ABOVE_30, *data_hub).has_value());
	data_hub->TemperatureStalenessThreshold = std::chrono::seconds(600);

	// On a pool + spa system the body that is not circulating reports a junk value.
	data_hub->ApplyPoolConfiguration(Kernel::PoolConfigurations::DualBody_SharedEquipment);
	data_hub->SpaTemp(Kernel::Temperature::ConvertToTemperatureInCelsius(1.0));
	const Condition spa{ Reading::SpaTemp, Comparison::Below, 30.0, Kernel::TemperatureUnits::Celsius };
	BOOST_CHECK(!CurrentReading(spa, *data_hub).has_value());

	const Condition salt{ Reading::Salt, Comparison::Below, 2700.0, {} };
	BOOST_CHECK(!CurrentReading(salt, *data_hub).has_value());
	data_hub->SaltLevel(2600.0 * Units::ppm);
	BOOST_CHECK_CLOSE(CurrentReading(salt, *data_hub).value_or(0.0), 2600.0, 0.01);
}

// -----------------------------------------------------------------------------
// Conditions
// -----------------------------------------------------------------------------

BOOST_AUTO_TEST_CASE(Condition_DecidesWhetherTheScheduleRuns)
{
	const auto no_reading = service->Create(DueNow(AIR_ABOVE_30));
	service->Tick();
	BOOST_CHECK_EQUAL(mock->calls, 0);
	BOOST_CHECK(RunStatus::Skipped == service->LastResult(no_reading.uuid)->status);
	BOOST_CHECK_EQUAL(service->LastResult(no_reading.uuid)->reason, "reading_unavailable");

	Air(30.0);   // "above" does not include the value itself
	const auto not_met = service->Create(DueNow(AIR_ABOVE_30));
	service->Tick();
	BOOST_CHECK_EQUAL(mock->calls, 0);
	BOOST_CHECK_EQUAL(service->LastResult(not_met.uuid)->reason, "condition_not_met");

	Air(31.0);
	const auto met = service->Create(DueNow(AIR_ABOVE_30));
	service->Tick();
	BOOST_CHECK_EQUAL(mock->calls, 1);
	BOOST_CHECK(RunStatus::Accepted == service->LastResult(met.uuid)->status);
}

BOOST_AUTO_TEST_CASE(Condition_AllMustBeMet)
{
	Air(31.0);
	auto schedule = DueNow(AIR_ABOVE_30);
	schedule.conditions.push_back(Condition{ Reading::AirTemp, Comparison::Below, 31.0, Kernel::TemperatureUnits::Celsius });
	service->Create(schedule);
	service->Tick();
	BOOST_CHECK_EQUAL(mock->calls, 0);
}

BOOST_AUTO_TEST_CASE(Condition_IsCheckedAgainBeforeABusyRetry)
{
	Air(31.0);
	mock->next = Interfaces::ICommandDispatcher::CommandResult::Busy;
	const auto schedule = service->Create(DueNow(AIR_ABOVE_30));
	service->Tick();
	BOOST_CHECK_EQUAL(mock->calls, 1);

	mock->next = Interfaces::ICommandDispatcher::CommandResult::Success;
	Air(29.0);
	now += SchedulerService::BUSY_RETRY_INTERVAL;
	service->Tick();
	BOOST_CHECK_EQUAL(mock->calls, 1);
	BOOST_CHECK(RunStatus::Skipped == service->LastResult(schedule.uuid)->status);
}

BOOST_AUTO_TEST_CASE(Condition_NotMet_LeavesAnEarlierWaitingCommandAlone)
{
	Air(20.0);
	mock->next = Interfaces::ICommandDispatcher::CommandResult::Busy;
	auto unconditional = DueNow(AIR_ABOVE_30);
	unconditional.conditions.clear();
	const auto waiting = service->Create(unconditional);
	service->Create(DueNow(AIR_ABOVE_30));

	service->Tick();
	BOOST_CHECK(RunStatus::Retrying == service->LastResult(waiting.uuid)->status);
}

// -----------------------------------------------------------------------------
// Threshold trigger
// -----------------------------------------------------------------------------

BOOST_AUTO_TEST_CASE(Threshold_RunsOncePerCrossing_AndNeedsTheMarginToRunAgain)
{
	const auto schedule = service->Create(WhenAirGoesAbove30(0));
	BOOST_CHECK(!service->NextRun(schedule).has_value());

	AirAndTick(25.0);
	AirAndTick(30.0);
	BOOST_CHECK_EQUAL(mock->calls, 0);

	AirAndTick(31.0);
	BOOST_CHECK_EQUAL(mock->calls, 1);

	// Hovering around the value, inside the 2 degree margin.
	AirAndTick(29.0);
	AirAndTick(31.0);
	BOOST_CHECK_EQUAL(mock->calls, 1);

	AirAndTick(28.0);
	AirAndTick(31.0);
	BOOST_CHECK_EQUAL(mock->calls, 2);
}

BOOST_AUTO_TEST_CASE(Threshold_FirstReading_NeverRunsTheSchedule)
{
	const auto schedule = service->Create(WhenAirGoesAbove30(0));
	AirAndTick(35.0);
	AirAndTick(35.0);
	BOOST_CHECK_EQUAL(mock->calls, 0);

	// An edit starts again from an unknown state.
	AirAndTick(25.0);
	BOOST_REQUIRE(service->Replace(schedule.uuid, schedule));
	AirAndTick(35.0);
	AirAndTick(35.0);
	BOOST_CHECK_EQUAL(mock->calls, 0);
}

BOOST_AUTO_TEST_CASE(Threshold_MustHoldWithoutInterruption)
{
	service->Create(WhenAirGoesAbove30(5));
	AirAndTick(25.0);
	AirAndTick(31.0);
	AirAndTick(31.0, 4min);
	AirAndTick(29.5);        // a dip restarts the hold time, although it is inside the margin
	AirAndTick(31.0);
	AirAndTick(31.0, 4min);
	BOOST_CHECK_EQUAL(mock->calls, 0);

	// So does a period without a reading.
	data_hub->TemperatureStalenessThreshold = std::chrono::seconds(-1);
	now += 1min;
	service->Tick();
	data_hub->TemperatureStalenessThreshold = std::chrono::seconds(600);
	AirAndTick(31.0);
	AirAndTick(31.0, 4min);
	BOOST_CHECK_EQUAL(mock->calls, 0);

	AirAndTick(31.0);
	BOOST_CHECK_EQUAL(mock->calls, 1);
}

BOOST_AUTO_TEST_CASE(Promotion_RefusesConditions)
{
	auto on = DueNow(AIR_ABOVE_30);
	auto off = on;
	off.minute = (on.minute + 30) % 60;
	off.action.type = ActionType::ButtonOff;

	std::string error;
	BOOST_CHECK(!BuildPromotionCandidate(on, off, error).has_value());
	on.conditions.clear();
	off.conditions.clear();
	BOOST_CHECK(BuildPromotionCandidate(on, off, error).has_value());
}

BOOST_AUTO_TEST_SUITE_END()
