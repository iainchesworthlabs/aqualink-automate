#include <algorithm>
#include <cstdint>
#include <filesystem>
#include <format>

#include <boost/asio/io_context.hpp>
#include <boost/test/unit_test.hpp>
#include <boost/uuid/random_generator.hpp>
#include <boost/uuid/uuid_io.hpp>

#include "energy/energy_settings.h"
#include "history/history_service.h"
#include "history/sqlite_db.h"
#include "options/options_history_options.h"
#include "simulator/simulated_past.h"
#include "simulator/simulated_pool.h"

#include "support/unit_test_hublocatorinjector.h"

using namespace AqualinkAutomate;

namespace
{
	constexpr std::int64_t NOW{ 1'800'000'000 };
	constexpr std::int64_t HOUR{ 3600 };
	constexpr std::int64_t DAY{ 24 * HOUR };
}
// unnamed namespace

BOOST_FIXTURE_TEST_SUITE(TestSuite_SimulatedPast, Test::HubLocatorInjector)

BOOST_AUTO_TEST_CASE(AddSimulatedPast_FillsAnEmptyHistory_Once)
{
	Options::History::HistorySettings settings;
	settings.db_path = ":memory:";
	settings.retention_days = 36500;

	boost::asio::io_context io_context;
	History::HistoryService history(io_context, *this, settings);
	history.Start();

	Simulator::AddSimulatedPast(history, NOW);

	// FindSeries does not give the times and the count.
	const auto pool_series = [&history]
	{
		const auto series = history.ListSeries();
		const auto it = std::ranges::find(series, "temp/pool", &History::HistoryService::SeriesInfo::key);
		BOOST_REQUIRE(it != series.end());
		return *it;
	};

	const auto pool = pool_series();
	BOOST_TEST(pool.count > 0);
	BOOST_TEST(pool.first_ts < NOW - (28 * DAY));
	BOOST_TEST(pool.last_ts > NOW - DAY);
	BOOST_TEST(history.SeriesExists("temp/spa"));

	const auto count = pool.count;
	Simulator::AddSimulatedPast(history, NOW);
	BOOST_TEST(pool_series().count == count);
}

BOOST_AUTO_TEST_CASE(AddSimulatedEnergyUse_AddsTheRunTimeOfEachDay)
{
	const auto path = std::filesystem::temp_directory_path() / std::format("aqualink-simulated-{}.db", boost::uuids::to_string(boost::uuids::random_generator()()));

	{
		History::SqliteDb db(path.string());
		db.Exec(
			"CREATE TABLE energy_daily(day TEXT, device TEXT, label TEXT, kwh REAL, cost REAL, runtime_seconds INTEGER, priced INTEGER, PRIMARY KEY (day, device));"
			"CREATE TABLE energy_coverage(day TEXT PRIMARY KEY, observed_seconds INTEGER);");

		Energy::EnergySettings settings;
		settings.currency = "AUD";
		settings.default_rate = 0.5;
		settings.rated_watts["Filter Pump"] = 1000.0;

		Simulator::AddSimulatedEnergyUse(path.string(), settings, NOW);

		// The start day and today are not complete. The pump runs for 8 hours on every other day,
		// and for 10 hours on a Saturday.
		History::SqliteStmt days(db, "SELECT COUNT(*), MIN(runtime_seconds), MAX(runtime_seconds), MIN(kwh), MIN(cost) FROM energy_daily JOIN energy_coverage USING (day) WHERE observed_seconds = 86400");
		BOOST_REQUIRE(days.Step());
		BOOST_TEST(days.ColumnInt64(0) >= 28);
		BOOST_TEST(days.ColumnInt64(1) == 8 * HOUR);
		BOOST_TEST(days.ColumnInt64(2) == 10 * HOUR);
		BOOST_TEST(days.ColumnDouble(3) == 8.0, boost::test_tools::tolerance(1e-6));
		BOOST_TEST(days.ColumnDouble(4) == 4.0, boost::test_tools::tolerance(1e-6));
	}

	std::filesystem::remove(path);
}

BOOST_AUTO_TEST_SUITE_END()
