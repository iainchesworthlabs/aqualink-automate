#include <chrono>
#include <ctime>

#include <boost/test/unit_test.hpp>

#include "simulator/simulated_pool.h"

using namespace AqualinkAutomate::Simulator;
using namespace std::chrono_literals;

namespace
{
	std::tm At(int hour, int minute, int week_day = 3)
	{
		std::tm local_time{};
		local_time.tm_hour = hour;
		local_time.tm_min = minute;
		local_time.tm_wday = week_day;
		return local_time;
	}
}
// unnamed namespace

BOOST_AUTO_TEST_SUITE(TestSuite_SimulatedPool)

BOOST_AUTO_TEST_CASE(WaterTemperature_NeedsTheFilterPump)
{
	SimulatedPool pool;
	BOOST_TEST(pool.WaterTemperature().has_value());

	pool.Switch(Equipment::FilterPump, false);
	BOOST_TEST(!pool.WaterTemperature().has_value());
	BOOST_TEST(pool.ChlorinatorOutput() == 0);
}

BOOST_AUTO_TEST_CASE(SpaMode_StartsThePump_AndStopsWithIt)
{
	SimulatedPool pool;
	pool.AllOff();

	pool.Switch(Equipment::Spa, true);
	BOOST_TEST(pool.IsOn(Equipment::FilterPump));

	pool.Switch(Equipment::FilterPump, false);
	BOOST_TEST(!pool.IsOn(Equipment::Spa));
}

BOOST_AUTO_TEST_CASE(Heater_HeatsToTheSetpoint_ThenWaits)
{
	SimulatedPool pool;
	pool.Setpoint(Equipment::PoolHeat) = 32;

	pool.Advance(1s, At(12, 0));
	BOOST_CHECK(HeaterState::Heating == pool.Heater(Equipment::PoolHeat));

	for (int second = 0; second < 600; ++second) { pool.Advance(1s, At(12, 0)); }
	BOOST_TEST(pool.WaterTemperature().value() == 32);
	BOOST_CHECK(HeaterState::Enabled == pool.Heater(Equipment::PoolHeat));

	pool.Switch(Equipment::PoolHeat, false);
	BOOST_CHECK(HeaterState::Off == pool.Heater(Equipment::PoolHeat));
}

BOOST_AUTO_TEST_CASE(Programs_SwitchEquipment_AtTheirTimes)
{
	SimulatedPool pool;
	pool.Programs(Equipment::Aux2) = { { .On = 60, .Off = 120 } };
	pool.Programs(Equipment::Aux3) = { { .On = 60, .Off = 120, .Days = "Weekends" } };

	pool.Advance(1s, At(0, 59));
	BOOST_TEST(!pool.IsOn(Equipment::Aux2));
	pool.Advance(60s, At(1, 0));
	BOOST_TEST(pool.IsOn(Equipment::Aux2));
	BOOST_TEST(!pool.IsOn(Equipment::Aux3));   // Wednesday

	// A person can still switch the equipment while its program runs.
	pool.Switch(Equipment::Aux2, false);
	pool.Advance(1s, At(1, 0));
	BOOST_TEST(!pool.IsOn(Equipment::Aux2));

	pool.Switch(Equipment::Aux2, true);
	pool.Advance(60s, At(2, 0));
	BOOST_TEST(!pool.IsOn(Equipment::Aux2));
}

BOOST_AUTO_TEST_CASE(Boost_RunsTheChlorinatorAtFullOutput_UntilItEnds)
{
	SimulatedPool pool;
	pool.Boost(true);
	BOOST_TEST(pool.ChlorinatorOutput() == 101);

	pool.Advance(SimulatedPool::BOOST_DURATION + 1s, At(12, 0));
	BOOST_TEST(!pool.BoostRemaining().has_value());
	BOOST_TEST(pool.ChlorinatorOutput() == pool.ChlorinatorPercent(Equipment::FilterPump));
}

BOOST_AUTO_TEST_SUITE_END()
