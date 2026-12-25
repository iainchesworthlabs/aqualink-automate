#include <chrono>
#include <ctime>
#include <string>
#include <utility>
#include <vector>

#include <boost/test/unit_test.hpp>

#include "jandy/devices/panel_clock_correction.h"
#include "kernel/panel_clock.h"
#include "platform/system_clock_sync.h"
#include "scheduling/controller_schedule.h"

using namespace AqualinkAutomate;
using Devices::PanelClockCorrection;
using Decision = PanelClockCorrection::Decision;

namespace
{
	using namespace std::chrono_literals;

	Scheduling::ControllerSchedule Program(int on_hour, int on_minute, int off_hour, int off_minute)
	{
		Scheduling::ControllerSchedule program;
		program.on_hour = on_hour;
		program.on_minute = on_minute;
		program.off_hour = off_hour;
		program.off_minute = off_minute;
		return program;
	}

	struct ClockFixture
	{
		ClockFixture()
		{
			// 10:20 local time, wherever the test runs.
			std::tm local{};
			local.tm_year = 126;
			local.tm_mon = 5;
			local.tm_mday = 10;
			local.tm_hour = 10;
			local.tm_min = 20;
			local.tm_isdst = -1;
			start = std::chrono::system_clock::from_time_t(std::mktime(&local));
			programs.Replace(Scheduling::ControllerScheduleStatus::Available, {});
		}

		PanelClockCorrection::Inputs Inputs(std::chrono::minutes after, std::chrono::minutes difference) const
		{
			const auto now = start + after;
			const auto local_time = Kernel::ToLocalMinute(now).value();
			return {
				.now = now,
				.reading = Kernel::PanelClockReading{ .PanelTime = local_time + difference, .LocalTime = local_time, .ReadAt = now },
				.clock_synchronised = true,
				.time_zone_known = true,
				.programs = &programs
			};
		}

		// The decision after the difference continued for long enough.
		Decision Confirmed(std::chrono::minutes difference)
		{
			BOOST_CHECK(Decision::Confirming == correction.Evaluate(Inputs(0min, difference)));
			return correction.Evaluate(Inputs(10min, difference));
		}

		std::chrono::system_clock::time_point start;
		Scheduling::ControllerScheduleStore programs;
		PanelClockCorrection correction;
	};
}

BOOST_FIXTURE_TEST_SUITE(TestSuite_PanelClockCorrection, ClockFixture)

BOOST_AUTO_TEST_CASE(SmallDifference_StaysAsItIs)
{
	BOOST_CHECK(Decision::Correct == correction.Evaluate(Inputs(0min, 2min)));
	BOOST_CHECK(Decision::Correct == correction.Evaluate(Inputs(30min, -2min)));
}

BOOST_AUTO_TEST_CASE(DifferenceThatContinues_SetsTheClock)
{
	BOOST_CHECK(Decision::Confirming == correction.Evaluate(Inputs(0min, -4min)));
	BOOST_CHECK(Decision::Confirming == correction.Evaluate(Inputs(9min, -4min)));
	BOOST_CHECK(Decision::SetClock == correction.Evaluate(Inputs(10min, -4min)));
}

BOOST_AUTO_TEST_CASE(OldOrMissingReading_DoesNothing)
{
	auto inputs = Inputs(0min, 60min);
	inputs.now += 6min;
	BOOST_CHECK(Decision::NoReading == correction.Evaluate(inputs));
	inputs.reading.reset();
	BOOST_CHECK(Decision::NoReading == correction.Evaluate(inputs));
}

BOOST_AUTO_TEST_CASE(ServerTimeThatIsNotCertain_DoesNothing)
{
	BOOST_REQUIRE(Decision::SetClock == Confirmed(60min));

	auto inputs = Inputs(11min, 60min);
	inputs.clock_synchronised = false;
	BOOST_CHECK(Decision::ClockNotSynchronised == correction.Evaluate(inputs));
	inputs.clock_synchronised.reset();
	BOOST_CHECK(Decision::ClockNotSynchronised == correction.Evaluate(inputs));

	inputs = Inputs(11min, 60min);
	inputs.time_zone_known = false;
	BOOST_CHECK(Decision::NoTimeZone == correction.Evaluate(inputs));
}

BOOST_AUTO_TEST_CASE(ProgramsNotRead_DoesNothing)
{
	BOOST_REQUIRE(Decision::SetClock == Confirmed(60min));

	programs.Replace(Scheduling::ControllerScheduleStatus::Available, { Program(1, 0, 2, 0) }, {}, 1);
	BOOST_CHECK(Decision::ProgramsUnknown == correction.Evaluate(Inputs(11min, 60min)));
	programs.Replace(Scheduling::ControllerScheduleStatus::PendingCapture, {});
	BOOST_CHECK(Decision::ProgramsUnknown == correction.Evaluate(Inputs(11min, 60min)));
}

// The local time is 10:30 and the panel shows 11:30 or 9:30.
BOOST_AUTO_TEST_CASE(ProgramBetweenTheTwoTimes_Waits)
{
	programs.Replace(Scheduling::ControllerScheduleStatus::Available, { Program(11, 0, 15, 0) });
	BOOST_CHECK(Decision::ProgramNearby == Confirmed(60min));
	BOOST_CHECK(Decision::Confirming == PanelClockCorrection{}.Evaluate(Inputs(10min, -60min)));
	BOOST_CHECK(Decision::SetClock == correction.Evaluate(Inputs(10min, -60min)));

	// A stop counts too.
	programs.Replace(Scheduling::ControllerScheduleStatus::Available, { Program(3, 0, 9, 26) });
	BOOST_CHECK(Decision::ProgramNearby == correction.Evaluate(Inputs(10min, -60min)));
	programs.Replace(Scheduling::ControllerScheduleStatus::Available, { Program(3, 0, 9, 24) });
	BOOST_CHECK(Decision::SetClock == correction.Evaluate(Inputs(10min, -60min)));
}

BOOST_AUTO_TEST_CASE(ProgramBetween_CrossesMidnightAndDates)
{
	const auto day = std::chrono::local_days{ std::chrono::year{ 2026 } / 6 / 10 };

	programs.Replace(Scheduling::ControllerScheduleStatus::Available, { Program(23, 58, 12, 0) });
	BOOST_CHECK(PanelClockCorrection::IsProgramBetween(programs, day + 0h + 1min, day - 5min));
	BOOST_CHECK(!PanelClockCorrection::IsProgramBetween(programs, day + 1h, day + 0h + 5min));

	// Only the date is wrong: the time of the day stays, so only a program near it matters.
	BOOST_CHECK(!PanelClockCorrection::IsProgramBetween(programs, day + 9h, day + 9h - std::chrono::days{ 400 }));
	BOOST_CHECK(PanelClockCorrection::IsProgramBetween(programs, day + 12h, day + 12h - std::chrono::days{ 400 }));
	BOOST_CHECK(PanelClockCorrection::IsProgramBetween(programs, day + 0h + 1min, day + 23h + 59min - std::chrono::days{ 3 }));
}

BOOST_AUTO_TEST_CASE(EndOfTheHour_Waits)
{
	BOOST_REQUIRE(Decision::SetClock == Confirmed(60min));
	BOOST_CHECK(Decision::EndOfHour == correction.Evaluate(Inputs(35min, 60min)));
	BOOST_CHECK(Decision::SetClock == correction.Evaluate(Inputs(40min, 60min)));
}

BOOST_AUTO_TEST_CASE(FailedAttempts_WaitAndThenStop)
{
	BOOST_REQUIRE(Decision::SetClock == Confirmed(60min));
	correction.NoteAttempt(start + 10min);
	BOOST_CHECK(Decision::RecentAttempt == correction.Evaluate(Inputs(30min, 60min)));
	BOOST_CHECK(Decision::SetClock == correction.Evaluate(Inputs(70min, 60min)));
	correction.NoteAttempt(start + 70min);
	correction.NoteAttempt(start + 130min);
	BOOST_CHECK(Decision::GivenUp == correction.Evaluate(Inputs(600min, 60min)));

	// A correct clock starts the count again.
	BOOST_CHECK(Decision::Correct == correction.Evaluate(Inputs(601min, 0min)));
	BOOST_CHECK(Decision::Confirming == correction.Evaluate(Inputs(602min, 60min)));
	BOOST_CHECK(Decision::SetClock == correction.Evaluate(Inputs(612min, 60min)));
}

BOOST_AUTO_TEST_CASE(TimeZone_UtcMeansNotSet)
{
	BOOST_CHECK(PanelClockCorrection::IsTimeZoneKnown("AEDT", "+1100"));
	BOOST_CHECK(PanelClockCorrection::IsTimeZoneKnown("GMT", "+0000"));
	BOOST_CHECK(!PanelClockCorrection::IsTimeZoneKnown("UTC", "+0000"));
	BOOST_CHECK(!PanelClockCorrection::IsTimeZoneKnown("Australia", "+0000"));   // no zone data for TZ
}

BOOST_AUTO_TEST_CASE(EachDecision_HasADescription)
{
	for (auto value = std::to_underlying(Decision::NoReading); value <= std::to_underlying(Decision::SetClock); ++value)
	{
		BOOST_CHECK(!PanelClockCorrection::Describe(static_cast<Decision>(value)).empty());
	}
}

// The answer depends on the computer. The call must only not fail.
BOOST_AUTO_TEST_CASE(SystemClockSync_CanBeRead)
{
	BOOST_CHECK_NO_THROW(static_cast<void>(Platform::IsSystemClockSynchronised()));
}

BOOST_AUTO_TEST_SUITE_END()
