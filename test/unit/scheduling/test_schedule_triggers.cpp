#include <algorithm>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <format>
#include <memory>
#include <string>
#include <system_error>

#include <boost/test/unit_test.hpp>

#include <boost/asio/io_context.hpp>
#include <boost/uuid/uuid.hpp>
#include <nlohmann/json.hpp>

#include "interfaces/icommanddispatcher.h"
#include "kernel/preferences_hub.h"
#include "options/options_scheduling_options.h"
#include "scheduling/promotion_constraints.h"
#include "scheduling/schedule.h"
#include "scheduling/scheduler_service.h"
#include "scheduling/sun_times.h"

#include "support/unit_test_hublocatorinjector.h"

using namespace AqualinkAutomate;
using namespace AqualinkAutomate::Scheduling;
using namespace std::chrono_literals;

//=============================================================================
// One-off and sunrise/sunset triggers: the JSON shape, when they come due, what
// happens when a one-off is late, and that neither can reach the controller's
// weekly programs.  Times are built relative to an injected clock, so the tests
// do not depend on the time zone of the machine.
//=============================================================================

namespace
{
	struct CountingDispatcher : Interfaces::ICommandDispatcher
	{
		int calls{ 0 };

		CommandResult Count() { ++calls; return CommandResult::Success; }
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

	std::optional<Schedule> Parse(const std::string& trigger, std::string& error)
	{
		const auto text = R"({ "name": "t", "trigger": )" + trigger + R"(, "action": { "type": "button_on", "target": "Pool Light" } })";
		return FromJson(nlohmann::json::parse(text), error);
	}

	constexpr GeoLocation MELBOURNE{ -37.8136, 144.9631 };
}
// anonymous namespace

struct TriggerFixture : Test::HubLocatorInjector
{
	TriggerFixture()
	{
		this->Register<Interfaces::ICommandDispatcher>(mock);
		static int counter = 0;
		settings.schedules_file = (std::filesystem::temp_directory_path() / ("aqualink_sched_triggers_" + std::to_string(++counter) + ".json")).string();
		RemoveFiles();
	}

	~TriggerFixture() { RemoveFiles(); }

	void RemoveFiles() const
	{
		std::error_code ec;
		std::filesystem::remove(settings.schedules_file, ec);
		std::filesystem::remove(settings.schedules_file + ".tmp", ec);
	}

	std::unique_ptr<SchedulerService> MakeService()
	{
		auto service = std::make_unique<SchedulerService>(io, *this, settings);
		service->SetClock([this] { return now; });
		return service;
	}

	// A one-off schedule at the local minute containing `tp`.
	static Schedule OnceAt(std::chrono::system_clock::time_point tp)
	{
		const auto lm = SchedulerService::DecomposeLocal(tp);
		Schedule s;
		s.name = "once";
		s.trigger = TriggerType::Once;
		s.date = std::chrono::year_month_day{
			std::chrono::year{ static_cast<int>(lm.key / 100000000) },
			std::chrono::month{ static_cast<unsigned>((lm.key / 1000000) % 100) },
			std::chrono::day{ static_cast<unsigned>((lm.key / 10000) % 100) } };
		s.hour = lm.hour;
		s.minute = lm.minute;
		s.action = Action{ ActionType::ButtonOn, "Pool Light", 0 };
		return s;
	}

	static Schedule Sunset(int offset_minutes)
	{
		Schedule s;
		s.name = "sunset";
		s.trigger = TriggerType::Sun;
		s.sun_event = SunEvent::Sunset;
		s.sun_offset_minutes = offset_minutes;
		s.days_of_week = 0x7F;
		s.action = Action{ ActionType::ButtonOn, "Pool Light", 0 };
		return s;
	}

	boost::asio::io_context io;
	std::shared_ptr<CountingDispatcher> mock{ std::make_shared<CountingDispatcher>() };
	Options::Scheduling::SchedulingSettings settings;
	// On a minute boundary, so that "one minute later" is exact.
	std::chrono::system_clock::time_point now{ std::chrono::sys_days{ std::chrono::year{ 2026 } / 12 / 24 } + 2h };
};

BOOST_FIXTURE_TEST_SUITE(TestSuite_ScheduleTriggers, TriggerFixture)

// -----------------------------------------------------------------------------
// JSON
// -----------------------------------------------------------------------------

BOOST_AUTO_TEST_CASE(Json_OnceAndSun_RoundTrip_WithoutWeeklyFields)
{
	for (const auto* trigger : {
		R"({"type":"once","date":"2028-02-29","time_local":"18:05"})",
		R"({"type":"sun","event":"sunrise","offset_minutes":-15,"days_of_week":96})" })
	{
		BOOST_TEST_CONTEXT(trigger)
		{
			std::string error;
			const auto schedule = Parse(trigger, error);
			BOOST_REQUIRE_MESSAGE(schedule.has_value(), error);

			const auto json = ToJson(*schedule);
			BOOST_CHECK_EQUAL(json["trigger"], nlohmann::json::parse(trigger));

			// An app version without triggers must reject the entry, not run it weekly.
			BOOST_CHECK(!json.contains("days_of_week"));
			BOOST_CHECK(!json.contains("time_local"));
		}
	}
}

BOOST_AUTO_TEST_CASE(Json_Weekly_KeepsItsOriginalShape)
{
	const auto original = nlohmann::json::parse(R"({ "uuid": "u", "name": "n", "enabled": true, "days_of_week": 31, "time_local": "08:00", "action": { "type": "button_on", "target": "Pump" } })");
	std::string error;

	const auto implicit = FromJson(original, error);
	BOOST_REQUIRE(implicit.has_value());
	BOOST_CHECK_EQUAL(ToJson(*implicit), original);

	auto explicit_weekly = original;
	explicit_weekly["trigger"] = { { "type", "weekly" } };
	const auto parsed = FromJson(explicit_weekly, error);
	BOOST_REQUIRE(parsed.has_value());
	BOOST_CHECK_EQUAL(ToJson(*parsed), original);
}

BOOST_AUTO_TEST_CASE(Json_InvalidTriggers_AreRejected)
{
	for (const auto* trigger : {
		"null", "7", R"("once")", "{}", R"({"type":"moon"})",
		R"({"type":"once","time_local":"18:00"})",
		R"({"type":"once","date":"2027-02-29","time_local":"18:00"})",
		R"({"type":"once","date":"2027-2-9","time_local":"18:00"})",
		R"({"type":"once","date":"2027-+1-09","time_local":"18:00"})",
		R"({"type":"once","date":"2027-02-09"})",
		R"({"type":"once","date":"2027-02-09","time_local":"25:00"})",
		R"({"type":"sun","days_of_week":1})",
		R"({"type":"sun","event":"noon","days_of_week":1})",
		R"({"type":"sun","event":"sunset"})",
		R"({"type":"sun","event":"sunset","days_of_week":128})",
		R"({"type":"sun","event":"sunset","days_of_week":1,"offset_minutes":361})",
		R"({"type":"sun","event":"sunset","days_of_week":1,"offset_minutes":"5"})" })
	{
		BOOST_TEST_CONTEXT(trigger)
		{
			std::string error;
			BOOST_CHECK(!Parse(trigger, error).has_value());
			BOOST_CHECK(!error.empty());
		}
	}
}

// -----------------------------------------------------------------------------
// One-off
// -----------------------------------------------------------------------------

BOOST_AUTO_TEST_CASE(Once_RunsOnce_ThenIsDisabled)
{
	auto service = MakeService();
	const auto schedule = service->Create(OnceAt(now + 1min));

	service->Tick();
	BOOST_CHECK_EQUAL(mock->calls, 0);

	now += 1min;
	service->Tick();
	service->Tick();
	BOOST_CHECK_EQUAL(mock->calls, 1);
	BOOST_CHECK(!service->Get(schedule.uuid)->enabled);
	BOOST_CHECK(RunStatus::Accepted == service->LastResult(schedule.uuid)->status);

	// The disabled state is on disk: a restart must not run it again.
	auto restarted = MakeService();
	restarted->Start();
	BOOST_REQUIRE_EQUAL(restarted->List().size(), 1u);
	restarted->Tick();
	BOOST_CHECK_EQUAL(mock->calls, 1);
}

BOOST_AUTO_TEST_CASE(Once_RunsLateWithinTheGracePeriod_AndIsMissedAfterIt)
{
	auto service = MakeService();
	const auto late = service->Create(OnceAt(now - SchedulerService::ONCE_GRACE_PERIOD));
	const auto too_late = service->Create(OnceAt(now - SchedulerService::ONCE_GRACE_PERIOD - 1min));

	service->Tick();
	BOOST_CHECK_EQUAL(mock->calls, 1);
	BOOST_CHECK(RunStatus::Accepted == service->LastResult(late.uuid)->status);
	BOOST_CHECK(RunStatus::Missed == service->LastResult(too_late.uuid)->status);
	BOOST_CHECK(!service->Get(too_late.uuid)->enabled);
}

BOOST_AUTO_TEST_CASE(Once_IsInThePast_FromTheMinuteAfter)
{
	auto service = MakeService();
	BOOST_CHECK(!service->IsInThePast(OnceAt(now + 1min)));
	BOOST_CHECK(!service->IsInThePast(OnceAt(now)));
	BOOST_CHECK(service->IsInThePast(OnceAt(now - 1min)));
}

// -----------------------------------------------------------------------------
// Sunrise / sunset
// -----------------------------------------------------------------------------

BOOST_AUTO_TEST_CASE(Sun_WithoutALocation_NeverComesDue)
{
	auto service = MakeService();
	const auto schedule = service->Create(Sunset(0));

	BOOST_CHECK(!service->NextRun(schedule).has_value());
	BOOST_CHECK(service->Describe(schedule)["next_run_local"].is_null());
}

BOOST_AUTO_TEST_CASE(Sun_RunsAtTheEventPlusTheOffset_OncePerDay)
{
	Find<Kernel::PreferencesHub>()->Location = MELBOURNE;
	auto service = MakeService();
	const auto schedule = service->Create(Sunset(-30));

	const auto sunset = SunEventTime(std::chrono::floor<std::chrono::days>(now), SunEvent::Sunset, MELBOURNE);
	BOOST_REQUIRE(sunset.has_value());
	const auto expected = std::chrono::floor<std::chrono::minutes>(*sunset - 30min);

	BOOST_REQUIRE(service->NextRun(schedule).has_value());
	BOOST_CHECK(*service->NextRun(schedule) == expected);

	now = expected - 1s;
	service->Tick();
	BOOST_CHECK_EQUAL(mock->calls, 0);

	now = expected;
	service->Tick();
	now += 30s;
	service->Tick();
	BOOST_CHECK_EQUAL(mock->calls, 1);

	// The following day it comes due again, about 24 hours later.
	now += 1min;
	const auto next = service->NextRun(schedule);
	BOOST_REQUIRE(next.has_value());
	BOOST_CHECK(*next - expected > 23h && *next - expected < 25h);
}

BOOST_AUTO_TEST_CASE(Sun_SkipsDaysThatAreNotSelected)
{
	Find<Kernel::PreferencesHub>()->Location = MELBOURNE;
	auto service = MakeService();

	const auto sunset = SunEventTime(std::chrono::floor<std::chrono::days>(now), SunEvent::Sunset, MELBOURNE);
	BOOST_REQUIRE(sunset.has_value());

	auto schedule = Sunset(0);
	schedule.days_of_week = static_cast<std::uint8_t>(0x7F & ~(1u << SchedulerService::DecomposeLocal(*sunset).weekday));
	service->Create(schedule);

	now = *sunset;
	service->Tick();
	BOOST_CHECK_EQUAL(mock->calls, 0);
}

// -----------------------------------------------------------------------------
// next_run_local and promotion
// -----------------------------------------------------------------------------

BOOST_AUTO_TEST_CASE(NextRun_Weekly_FindsTheNextSelectedDay_AndIsNotWrittenToTheFile)
{
	auto service = MakeService();

	const auto target = now + 72h;
	auto schedule = OnceAt(target);
	schedule.trigger = TriggerType::Weekly;
	schedule.days_of_week = static_cast<std::uint8_t>(1u << SchedulerService::DecomposeLocal(target).weekday);
	schedule = service->Create(schedule);

	BOOST_REQUIRE(service->NextRun(schedule).has_value());
	BOOST_CHECK(*service->NextRun(schedule) == target);

	const auto lm = SchedulerService::DecomposeLocal(target);
	const auto text = service->Describe(schedule)["next_run_local"].get<std::string>();
	BOOST_CHECK_EQUAL(text.substr(11), std::format("{:02d}:{:02d}", lm.hour, lm.minute));
	BOOST_CHECK(!service->DescribeForFile(schedule).contains("next_run_local"));

	schedule.enabled = false;
	BOOST_CHECK(!service->NextRun(schedule).has_value());
}

BOOST_AUTO_TEST_CASE(Promotion_RefusesSchedulesThatAreNotWeekly)
{
	auto on = OnceAt(now);
	auto off = OnceAt(now + 60min);
	off.action.type = ActionType::ButtonOff;

	std::string error;
	BOOST_CHECK(!BuildPromotionCandidate(on, off, error).has_value());
	BOOST_CHECK(!error.empty());

	on.trigger = TriggerType::Weekly;
	off.trigger = TriggerType::Weekly;
	BOOST_CHECK(BuildPromotionCandidate(on, off, error).has_value());
}

BOOST_AUTO_TEST_SUITE_END()
