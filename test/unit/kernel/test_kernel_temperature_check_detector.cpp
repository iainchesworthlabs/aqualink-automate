#include <chrono>
#include <map>
#include <optional>

#include <boost/test/unit_test.hpp>
#include <boost/uuid/uuid.hpp>

#include "kernel/temperature_check_detector.h"

using namespace AqualinkAutomate;
using namespace std::chrono_literals;

namespace
{
	constexpr boost::uuids::uuid SOLAR_HEAT{ { 1 } };
	constexpr boost::uuids::uuid POOL_HEAT{ { 2 } };

	// A panel with a pump and two heaters. The times are the local times of a recorded day.
	struct RecordedPanel
	{
		Kernel::TemperatureCheckDetector detector;
		Kernel::TemperatureCheckDetector::PanelState state{ .IsPumpOn = false, .EnabledHeaters = { { SOLAR_HEAT, true }, { POOL_HEAT, false } } };

		static Kernel::TemperatureCheckDetector::TimePoint At(std::chrono::seconds time_of_day)
		{
			return Kernel::TemperatureCheckDetector::TimePoint{ 1000h + time_of_day };
		}

		void Pump(std::optional<bool> is_on, std::chrono::seconds time_of_day)
		{
			state.IsPumpOn = is_on;
			detector.Update(state, At(time_of_day));
		}

		void Heater(const boost::uuids::uuid& id, bool is_enabled, std::chrono::seconds time_of_day)
		{
			state.EnabledHeaters[id] = is_enabled;
			detector.Update(state, At(time_of_day));
		}

		bool IsCheck(std::chrono::seconds time_of_day) const
		{
			return detector.IsInProgress(At(time_of_day));
		}
	};
}

BOOST_AUTO_TEST_SUITE(TemperatureCheckDetector_TestSuite)

BOOST_AUTO_TEST_CASE(RecordedDay_HourlyChecksAreRecognised)
{
	RecordedPanel panel;
	panel.Pump(true, 12h);
	panel.Heater(SOLAR_HEAT, false, 12h);
	panel.Heater(POOL_HEAT, true, 12h);
	BOOST_CHECK(!panel.IsCheck(12h));

	// 25 December 2026: the pool heater reached its set point, and the pump stopped.
	panel.Pump(false, 12h + 32min + 21s);
	panel.Pump(true, 13h + 32min + 6s);
	BOOST_CHECK(panel.IsCheck(13h + 32min + 6s));
	BOOST_CHECK(panel.IsCheck(13h + 35min + 20s));
	panel.Pump(false, 13h + 35min + 21s);
	BOOST_CHECK(!panel.IsCheck(13h + 35min + 21s));

	// The panel changed from the pool heater to solar heat, and checked 59 seconds later.
	panel.Heater(SOLAR_HEAT, true, 14h + 4min + 33s);
	panel.Heater(POOL_HEAT, false, 14h + 4min + 40s);
	panel.Pump(true, 14h + 5min + 32s);
	BOOST_CHECK(panel.IsCheck(14h + 5min + 32s));
	panel.Pump(false, 14h + 8min + 28s);

	panel.Pump(true, 15h + 8min + 35s);
	BOOST_CHECK(panel.IsCheck(15h + 8min + 35s));
	panel.Pump(false, 15h + 11min + 33s);
	panel.Pump(true, 16h + 11min + 36s);
	BOOST_CHECK(panel.IsCheck(16h + 11min + 36s));
	panel.Pump(false, 16h + 14min + 49s);

	// This time the panel decided to heat, and the pump stayed on.
	panel.Pump(true, 17h + 14min + 42s);
	BOOST_CHECK(panel.IsCheck(17h + 14min + 42s));
	BOOST_CHECK(!panel.IsCheck(17h + 18min + 43s));
}

BOOST_AUTO_TEST_CASE(StartAfterTimeoutMode_IsACheck)
{
	RecordedPanel panel;
	panel.Pump(true, 16h);
	panel.Pump(false, 16h + 16min + 7s);

	// 26 December 2026.
	panel.state.IsNormalMode = false;
	panel.Pump(false, 17h + 5min + 17s);
	panel.state.IsNormalMode = true;
	panel.Pump(false, 17h + 5min + 33s);
	panel.Pump(true, 17h + 6min + 43s);
	BOOST_CHECK(panel.IsCheck(17h + 6min + 43s));
}

BOOST_AUTO_TEST_CASE(FirstCheckOfTheDay_UsesTheClockOfThePanel)
{
	RecordedPanel panel;
	panel.Pump(false, 1h);

	// 27 December 2026: the clock of the panel was more than 4 minutes behind.
	panel.state.TimeOfDay = 9h;
	panel.Pump(true, 9h + 4min + 27s);
	BOOST_CHECK(panel.IsCheck(9h + 4min + 27s));

	RecordedPanel later;
	later.Pump(false, 1h);
	later.state.TimeOfDay = 9h + 4min;
	later.Pump(true, 9h + 8min);
	BOOST_CHECK(!later.IsCheck(9h + 8min));
}

BOOST_AUTO_TEST_CASE(OtherStarts_AreNotChecks)
{
	const auto start = 11h + 3min;
	const auto is_check = [start](const auto& prepare, std::chrono::seconds started_at)
	{
		RecordedPanel panel;
		panel.Pump(true, 10h);
		panel.Pump(false, 10h + 3min);
		prepare(panel);
		panel.Pump(true, started_at);
		return panel.IsCheck(started_at);
	};
	const auto nothing = [](RecordedPanel&) {};

	BOOST_CHECK(is_check(nothing, start));

	// Not at the expected time.
	BOOST_CHECK(!is_check(nothing, start - 30min));
	BOOST_CHECK(!is_check(nothing, start + 5min));
	// No heater is enabled.
	BOOST_CHECK(!is_check([](RecordedPanel& panel) { panel.state.EnabledHeaters[SOLAR_HEAT] = false; }, start));
	// Spa mode and Service mode have their own reasons to run the pump.
	BOOST_CHECK(!is_check([](RecordedPanel& panel) { panel.state.IsSpaMode = true; }, start));
	BOOST_CHECK(!is_check([](RecordedPanel& panel) { panel.state.IsNormalMode = false; }, start));
	// The app sent the command.
	BOOST_CHECK(!is_check([start](RecordedPanel& panel) { panel.detector.NotePumpCommand(RecordedPanel::At(start - 5s)); }, start));
}

BOOST_AUTO_TEST_CASE(UnknownStates_AreNotChanges)
{
	// The pump already ran when the app started.
	RecordedPanel panel;
	panel.state.TimeOfDay = 9h;
	panel.Pump(std::nullopt, 9h);
	panel.Pump(true, 9h + 1s);
	BOOST_CHECK(!panel.IsCheck(9h + 1s));

	// The states are unknown for a moment while the app reads the panel again.
	panel.state.TimeOfDay.reset();
	panel.Pump(false, 10h);
	panel.state.EnabledHeaters.clear();
	panel.Pump(std::nullopt, 10h + 10min);
	panel.Heater(SOLAR_HEAT, true, 10h + 11min);
	panel.Pump(true, 10h + 12min);
	BOOST_CHECK(!panel.IsCheck(10h + 12min));
}

BOOST_AUTO_TEST_SUITE_END()
