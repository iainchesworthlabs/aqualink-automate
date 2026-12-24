#include <chrono>
#include <cstdint>
#include <filesystem>
#include <format>
#include <limits>
#include <map>
#include <memory>
#include <string>
#include <system_error>

#include <boost/test/unit_test.hpp>

#include <boost/asio/io_context.hpp>
#include <boost/uuid/string_generator.hpp>
#include <boost/uuid/uuid.hpp>
#include <boost/uuid/uuid_io.hpp>

#include "exceptions/exception_history_databaseerror.h"
#include "history/history_service.h"
#include "history/sqlite_db.h"
#include "kernel/auxillary_devices/auxillary_device.h"
#include "kernel/auxillary_traits/auxillary_traits_types.h"
#include "kernel/data_hub.h"
#include "kernel/orp.h"
#include "kernel/ph.h"
#include "kernel/preferences_hub.h"
#include "kernel/statistics_hub.h"
#include "kernel/temperature.h"
#include "options/options_history_options.h"
#include "types/units_dimensionless.h"

#include "support/unit_test_hublocatorinjector.h"

using namespace AqualinkAutomate;

namespace
{
	Options::History::HistorySettings MemorySettings()
	{
		Options::History::HistorySettings s;
		s.db_path = ":memory:";
		s.retention_days = 90;
		s.flush_seconds = 10;
		return s;
	}
}

//=============================================================================
// RAII SQLite wrapper
//=============================================================================
BOOST_AUTO_TEST_SUITE(TestSuite_SqliteDb)

BOOST_AUTO_TEST_CASE(SqliteDb_PreparedStatementRoundTrip)
{
	History::SqliteDb db(":memory:");
	db.Exec("CREATE TABLE t(id INTEGER PRIMARY KEY, k TEXT, v REAL);");

	{
		History::SqliteStmt insert(db, "INSERT INTO t(k, v) VALUES(?, ?)");
		insert.Bind(1, std::string{ "alpha" });
		insert.Bind(2, 3.5);
		BOOST_CHECK(!insert.Step()); // INSERT yields no row
	}

	History::SqliteStmt select(db, "SELECT k, v FROM t WHERE k = ?");
	select.Bind(1, std::string{ "alpha" });
	BOOST_REQUIRE(select.Step());
	BOOST_CHECK_EQUAL(select.ColumnText(0), "alpha");
	BOOST_CHECK_EQUAL(select.ColumnDouble(1), 3.5);
	BOOST_CHECK(!select.Step());
}

BOOST_AUTO_TEST_CASE(SqliteDb_TransactionRollbackOnScopeExit)
{
	History::SqliteDb db(":memory:");
	db.Exec("CREATE TABLE t(v INTEGER);");

	{
		History::SqliteTransaction txn(db);
		db.Exec("INSERT INTO t(v) VALUES(1);");
		// No Commit() -> destructor rolls back.
	}

	History::SqliteStmt count(db, "SELECT COUNT(*) FROM t");
	BOOST_REQUIRE(count.Step());
	BOOST_CHECK_EQUAL(count.ColumnInt64(0), 0);
}

BOOST_AUTO_TEST_CASE(SqliteDb_OpenInvalidPathThrows)
{
	// A path under a non-existent directory cannot be created.
	BOOST_CHECK_THROW(History::SqliteDb db("R:/this/dir/does/not/exist/h.db"), AqualinkAutomate::Exceptions::History_DatabaseError);
}

BOOST_AUTO_TEST_SUITE_END()

//=============================================================================
// HistoryService sampling / downsampling / retention
//=============================================================================
BOOST_FIXTURE_TEST_SUITE(TestSuite_HistoryService, Test::HubLocatorInjector)

BOOST_AUTO_TEST_CASE(RecordNumeric_ThrottlesWithinMinInterval)
{
	boost::asio::io_context io;
	History::HistoryService service(io, *this, MemorySettings());

	std::int64_t now = 1'000'000;
	service.SetClock([&now] { return now; });
	service.Start();

	service.RecordNumeric("temp/pool", "C", 20.0);           // buffered
	now += 30;                                                // within 60s
	service.RecordNumeric("temp/pool", "C", 21.0);           // throttled
	now += 40;                                                // now 70s after first
	service.RecordNumeric("temp/pool", "C", 22.0);           // buffered

	auto series = service.ListSeries();
	BOOST_REQUIRE_EQUAL(series.size(), 1u);
	BOOST_CHECK_EQUAL(series.front().key, "temp/pool");
	BOOST_CHECK_EQUAL(series.front().unit, "C");
	BOOST_CHECK_EQUAL(series.front().count, 2); // throttled middle sample dropped
}

BOOST_AUTO_TEST_CASE(RecordNumeric_HeartbeatBypassesThrottle)
{
	boost::asio::io_context io;
	History::HistoryService service(io, *this, MemorySettings());

	std::int64_t now = 1'000'000;
	service.SetClock([&now] { return now; });
	service.Start();

	service.RecordNumeric("temp/pool", "C", 20.0);                         // buffered
	now += 5;
	service.RecordNumeric("temp/pool", "C", 20.0, /*is_heartbeat=*/true);  // bypass -> buffered

	auto series = service.ListSeries();
	BOOST_REQUIRE_EQUAL(series.size(), 1u);
	BOOST_CHECK_EQUAL(series.front().count, 2);
}

BOOST_AUTO_TEST_CASE(QuerySeries_BucketAveragedDownsample)
{
	boost::asio::io_context io;
	History::HistoryService service(io, *this, MemorySettings());

	std::int64_t now = 0;
	service.SetClock([&now] { return now; });
	service.Start();

	// Four samples at ts 0,10,20,30 -> values 2,4,6,8 (heartbeat bypasses throttle).
	const std::int64_t ts[] = { 0, 10, 20, 30 };
	const double vals[] = { 2.0, 4.0, 6.0, 8.0 };
	for (int i = 0; i < 4; ++i)
	{
		now = ts[i];
		service.RecordNumeric("temp/pool", "C", vals[i], /*is_heartbeat=*/true);
	}

	// from=0,to=40,max_points=2 -> bucket=20. floor(ts/20)*20: {0,10}->0, {20,30}->20.
	auto points = service.QuerySeries("temp/pool", 0, 40, 2);
	BOOST_REQUIRE_EQUAL(points.size(), 2u);
	BOOST_CHECK_EQUAL(points[0].ts, 0);
	BOOST_CHECK_EQUAL(points[0].value, 3.0); // avg(2,4)
	BOOST_CHECK_EQUAL(points[1].ts, 20);
	BOOST_CHECK_EQUAL(points[1].value, 7.0); // avg(6,8)
}

BOOST_AUTO_TEST_CASE(SummariseSeries_GivesTheExtremesThatAveragingHides)
{
	boost::asio::io_context io;
	History::HistoryService service(io, *this, MemorySettings());
	std::int64_t now = 100;
	service.SetClock([&now] { return now; });
	service.Start();

	for (const double value : { 10.0, 40.0, 10.0, 20.0 })
	{
		service.RecordNumeric("temp/pool", "C", value, /*is_heartbeat=*/true);
		now += 10;
	}

	const auto summary = service.SummariseSeries("temp/pool", 0, 200);
	BOOST_REQUIRE(summary.has_value());
	BOOST_CHECK_EQUAL(summary->min, 10.0);
	BOOST_CHECK_EQUAL(summary->max, 40.0);
	BOOST_CHECK_EQUAL(summary->avg, 20.0);
	BOOST_CHECK(!service.SummariseSeries("temp/pool", 0, 50).has_value());
}

BOOST_AUTO_TEST_CASE(QueryStates_KeepsChangesAndCountsTheTimeOn)
{
	boost::asio::io_context io;
	History::HistoryService service(io, *this, MemorySettings());
	std::int64_t now = 0;
	service.SetClock([&now] { return now; });
	service.Start();

	const auto record = [&](std::int64_t ts, double value) { now = ts; service.RecordState("device/pump", value); };
	record(100, 1.0);
	record(200, 1.0);   // recorded again without a change
	record(300, 0.0);
	record(500, 1.0);
	now = 600;

	// From before the first sample: the state until then is not known.
	auto window = service.QueryStates("device/pump", 0, 1000, 100);
	BOOST_CHECK(!window.initial.has_value());
	BOOST_REQUIRE_EQUAL(window.transitions.size(), 3u);
	BOOST_CHECK_EQUAL(window.transitions[1].ts, 300);
	BOOST_CHECK_EQUAL(window.on_seconds, 200 + 100);   // counted to the present, not to the end of the window

	// The window starts in a run.
	window = service.QueryStates("device/pump", 250, 550, 100);
	BOOST_REQUIRE(window.initial.has_value());
	BOOST_CHECK_EQUAL(window.initial.value(), 1.0);
	BOOST_CHECK_EQUAL(window.transitions.size(), 2u);
	BOOST_CHECK_EQUAL(window.on_seconds, 50 + 50);

	// On for the whole window, with no change in it.
	window = service.QueryStates("device/pump", 210, 290, 100);
	BOOST_CHECK(window.transitions.empty());
	BOOST_CHECK_EQUAL(window.on_seconds, 80);
}

BOOST_AUTO_TEST_CASE(QueryStates_JoinsRunsWhenThereAreTooManyChanges)
{
	boost::asio::io_context io;
	History::HistoryService service(io, *this, MemorySettings());
	std::int64_t now = 0;
	service.SetClock([&now] { return now; });
	service.Start();

	// Ten runs of 60 s with pauses of 40 s, then a long pause and one more run.
	for (int i = 0; i < 10; ++i)
	{
		now = i * 100;
		service.RecordState("device/heater", 1.0);
		now += 60;
		service.RecordState("device/heater", 0.0);
	}
	now = 9000;
	service.RecordState("device/heater", 1.0);
	now = 9500;
	service.RecordState("device/heater", 0.0);
	now = 10000;

	const auto window = service.QueryStates("device/heater", 0, 10000, 10);
	BOOST_REQUIRE_EQUAL(window.transitions.size(), 4u);
	BOOST_CHECK_EQUAL(window.transitions[0].ts, 0);
	BOOST_CHECK_EQUAL(window.transitions[1].ts, 960);
	BOOST_CHECK_EQUAL(window.transitions[2].ts, 9000);
	BOOST_CHECK_EQUAL(window.on_seconds, 600 + 500);
}

BOOST_AUTO_TEST_CASE(QuerySeries_UnknownKeyEmpty_KnownKeyExists)
{
	boost::asio::io_context io;
	History::HistoryService service(io, *this, MemorySettings());
	std::int64_t now = 500;
	service.SetClock([&now] { return now; });
	service.Start();

	service.RecordNumeric("chem/salt_ppm", "ppm", 3200.0, true);
	service.Flush();

	BOOST_CHECK(service.SeriesExists("chem/salt_ppm"));
	BOOST_CHECK(!service.SeriesExists("nope/missing"));
}

BOOST_AUTO_TEST_CASE(PurgeOld_DropsSamplesBeyondRetention)
{
	boost::asio::io_context io;
	auto settings = MemorySettings();
	settings.retention_days = 90;
	History::HistoryService service(io, *this, settings);

	std::int64_t now = 0;
	service.SetClock([&now] { return now; });
	service.Start();

	// PurgeOld reads retention live from PreferencesHub (seeded from the CLI).
	Find<Kernel::PreferencesHub>()->HistoryRetentionDays = 90;

	// One sample 100 days ago, one "now".
	const std::int64_t reference = 1'000'000'000;
	now = reference - (100 * 86400);
	service.RecordNumeric("temp/pool", "C", 10.0, true);
	now = reference;
	service.RecordNumeric("temp/pool", "C", 20.0, true);
	service.Flush();

	service.PurgeOld(); // cutoff = now - 90d -> the 100-day-old row is removed.

	auto series = service.ListSeries();
	BOOST_REQUIRE_EQUAL(series.size(), 1u);
	BOOST_CHECK_EQUAL(series.front().count, 1);
}

BOOST_AUTO_TEST_CASE(HourlySummaries_OutliveTheSamples)
{
	boost::asio::io_context io;
	auto settings = MemorySettings();
	settings.summary_retention_days = 1000;
	History::HistoryService service(io, *this, settings);
	Find<Kernel::PreferencesHub>()->HistoryRetentionDays = 90;

	constexpr std::int64_t DAY = 86400;
	constexpr std::int64_t T0 = 20'000 * DAY;
	std::int64_t now = T0;
	service.SetClock([&now] { return now; });
	service.Start();

	const auto reading = [&](std::int64_t ts, double value) { now = ts; service.RecordNumeric("temp/pool", "C", value, /*is_heartbeat=*/true); };
	reading(T0 + 60, 10.0);
	reading(T0 + 120, 20.0);
	reading(T0 + 180, 60.0);
	reading(T0 + 3600, 40.0);
	now = T0 + (200 * DAY);
	reading(now, 5.0);

	service.PurgeOld();
	BOOST_CHECK_EQUAL(service.CountSamples("temp/pool", 0, now), 1);

	// A long window: summaries, then the sample of the current hour.
	const auto summary = service.SummariseSeries("temp/pool", T0, now);
	BOOST_REQUIRE(summary.has_value());
	BOOST_CHECK_EQUAL(summary->min, 5.0);
	BOOST_CHECK_EQUAL(summary->max, 60.0);
	BOOST_CHECK_CLOSE(summary->avg, 27.0, 0.001);   // weighted by the number of samples

	const auto points = service.QuerySeries("temp/pool", T0, now, 200);
	BOOST_REQUIRE_EQUAL(points.size(), 2u);
	BOOST_CHECK_CLOSE(points[0].value, 32.5, 0.001);
	BOOST_CHECK_EQUAL(points[1].value, 5.0);

	// A short window in the purged period also reads the summaries.
	BOOST_CHECK_EQUAL(service.QuerySeries("temp/pool", T0, T0 + DAY, 500).size(), 2u);

	std::vector<History::HistoryService::HourlySummary> hours;
	service.VisitHours("temp/pool", T0, T0 + DAY, [&hours](const auto& hour) { hours.push_back(hour); });
	BOOST_REQUIRE_EQUAL(hours.size(), 2u);
	BOOST_CHECK_EQUAL(hours[0].hour, T0);
	BOOST_CHECK_EQUAL(hours[0].count, 3);
	BOOST_CHECK_CLOSE(hours[0].reading->avg, 30.0, 0.001);
	BOOST_CHECK(!hours[0].on_seconds.has_value());

	const auto series = service.ListSeries();
	BOOST_REQUIRE_EQUAL(series.size(), 1u);
	BOOST_CHECK_EQUAL(series.front().first_ts, T0);
	BOOST_CHECK_EQUAL(series.front().last_ts, now);

	// Past their own retention period the summaries go too.
	now += 1000 * DAY;
	service.PurgeOld();
	BOOST_CHECK_EQUAL(service.CountHours("temp/pool", T0, T0 + DAY), 0);
}

BOOST_AUTO_TEST_CASE(HourlySummaries_KeepTheTimeOnOfADevice)
{
	boost::asio::io_context io;
	History::HistoryService service(io, *this, MemorySettings());
	Find<Kernel::PreferencesHub>()->HistoryRetentionDays = 90;

	constexpr std::int64_t DAY = 86400;
	constexpr std::int64_t HOUR = 3600;
	constexpr std::int64_t T0 = 20'000 * DAY;
	std::int64_t now = T0;
	service.SetClock([&now] { return now; });
	service.Start();

	// On from 00:30 to 03:15, then on again from day 50 without a further change.
	const auto record = [&](std::int64_t ts, double value) { now = ts; service.RecordState("device/pump", value); };
	record(T0 + (HOUR / 2), 1.0);
	record(T0 + (3 * HOUR) + 900, 0.0);
	record(T0 + (50 * DAY), 1.0);
	now = T0 + (200 * DAY);
	service.PurgeOld();

	std::vector<std::int64_t> on_seconds;
	service.VisitHours("device/pump", T0, T0 + DAY, [&on_seconds](const auto& hour) { on_seconds.push_back(hour.on_seconds.value()); });
	const std::vector<std::int64_t> expected{ 1800, 3600, 3600, 900 };
	BOOST_CHECK_EQUAL_COLLECTIONS(on_seconds.begin(), on_seconds.end(), expected.begin(), expected.end());

	const auto window = service.QueryStates("device/pump", T0, now, 2000);
	BOOST_REQUIRE_EQUAL(window.transitions.size(), 3u);
	BOOST_CHECK_EQUAL(window.transitions[0].ts, T0 + (HOUR / 2));
	BOOST_CHECK_EQUAL(window.transitions[1].ts, T0 + (3 * HOUR) + 900);
	BOOST_CHECK_EQUAL(window.transitions[2].ts, T0 + (50 * DAY));
	BOOST_CHECK_EQUAL(window.on_seconds, 9900 + (150 * DAY));

	// The change that switched it on was purged with its hour, but the state is still known.
	const auto recent = service.QueryStates("device/pump", now - DAY, now, 2000);
	BOOST_REQUIRE(recent.initial.has_value());
	BOOST_CHECK_EQUAL(recent.on_seconds, DAY);
	BOOST_REQUIRE_EQUAL(service.ListSeries().size(), 1u);
	BOOST_CHECK_EQUAL(service.ListSeries().front().last_value, 1.0);
}

BOOST_AUTO_TEST_CASE(HourlySummaries_ContinueAfterARestart)
{
	const auto path = std::filesystem::temp_directory_path() / "aqualink_history_hourly.db";
	std::error_code ec;
	std::filesystem::remove(path, ec);
	auto settings = MemorySettings();
	settings.db_path = path.string();

	constexpr std::int64_t T0 = 20'000 * 86400;
	std::int64_t now = T0;
	const auto run = [&](std::int64_t ts, double value)
		{
			boost::asio::io_context io;
			History::HistoryService service(io, *this, settings);
			now = ts;
			service.SetClock([&now] { return now; });
			service.Start();
			service.RecordNumeric("temp/pool", "C", value, /*is_heartbeat=*/true);
			service.Stop();
		};
	run(T0 + 10, 10.0);
	run(T0 + 20, 30.0);     // the same hour, before it was summarised
	run(T0 + 3700, 50.0);
	run(T0 + 7300, 70.0);

	boost::asio::io_context io;
	History::HistoryService service(io, *this, settings);
	service.SetClock([&now] { return now; });
	service.Start();
	std::vector<double> averages;
	service.VisitHours("temp/pool", 0, now, [&averages](const auto& hour) { averages.push_back(hour.reading->avg); });
	service.Stop();
	const std::vector<double> expected{ 20.0, 50.0 };
	BOOST_CHECK_EQUAL_COLLECTIONS(averages.begin(), averages.end(), expected.begin(), expected.end());
	std::filesystem::remove(path, ec);
}

BOOST_AUTO_TEST_CASE(RecordState_StoresTransitionsAsStateSeries)
{
	boost::asio::io_context io;
	History::HistoryService service(io, *this, MemorySettings());
	std::int64_t now = 42;
	service.SetClock([&now] { return now; });
	service.Start();

	service.RecordState("device/pool_pump/state", 1.0);
	now += 5;
	service.RecordState("device/pool_pump/state", 0.0); // transitions are never throttled

	auto series = service.ListSeries();
	BOOST_REQUIRE_EQUAL(series.size(), 1u);
	BOOST_CHECK_EQUAL(series.front().key, "device/pool_pump/state");
	BOOST_CHECK_EQUAL(series.front().unit, "state");
	BOOST_CHECK_EQUAL(series.front().count, 2);
}

BOOST_AUTO_TEST_CASE(RecordDeviceState_KeysByUuidAndCarriesLabel)
{
	boost::asio::io_context io;
	History::HistoryService service(io, *this, MemorySettings());
	std::int64_t now = 100;
	service.SetClock([&now] { return now; });
	service.Start();

	service.RecordDeviceState("device/uuid-aux5", "Pool Light", 1.0);

	auto series = service.ListSeries();
	BOOST_REQUIRE_EQUAL(series.size(), 1u);
	BOOST_CHECK_EQUAL(series.front().key, "device/uuid-aux5");
	BOOST_CHECK_EQUAL(series.front().unit, "state");
	BOOST_CHECK_EQUAL(series.front().label, "Pool Light");
	BOOST_CHECK_EQUAL(series.front().count, 1);
}

BOOST_AUTO_TEST_CASE(RecordDeviceState_RelabelUpdatesInPlaceWithoutDuplicating)
{
	// A device boots as "Aux5" then is renamed "Pool Light" once discovered. The
	// UUID key is stable across the rename, so a single series accumulates and the
	// most-recent label wins — this is the duplicate-in-the-filter fix.
	boost::asio::io_context io;
	History::HistoryService service(io, *this, MemorySettings());
	std::int64_t now = 100;
	service.SetClock([&now] { return now; });
	service.Start();

	service.RecordDeviceState("device/uuid-1", "Aux5", 1.0);
	now += 5;
	service.RecordDeviceState("device/uuid-1", "Pool Light", 0.0);

	auto series = service.ListSeries();
	BOOST_REQUIRE_EQUAL(series.size(), 1u);
	BOOST_CHECK_EQUAL(series.front().key, "device/uuid-1");
	BOOST_CHECK_EQUAL(series.front().label, "Pool Light");
	BOOST_CHECK_EQUAL(series.front().count, 2);
}

BOOST_AUTO_TEST_CASE(RecordDeviceState_FoldsLegacyLabelKeyedSeries)
{
	// Simulate an old database holding a legacy label-keyed series. The first
	// UUID-keyed recording with the matching label folds the legacy samples into
	// the canonical series and drops the legacy row, leaving exactly one series.
	boost::asio::io_context io;
	History::HistoryService service(io, *this, MemorySettings());
	std::int64_t now = 100;
	service.SetClock([&now] { return now; });
	service.Start();

	service.RecordState("device/pool_light/state", 1.0);   // legacy scheme
	now += 5;
	service.RecordState("device/pool_light/state", 0.0);
	service.Flush();

	now += 5;
	service.RecordDeviceState("device/uuid-1", "Pool Light", 1.0);   // canonical scheme
	service.Flush();

	auto series = service.ListSeries();
	BOOST_REQUIRE_EQUAL(series.size(), 1u);
	BOOST_CHECK_EQUAL(series.front().key, "device/uuid-1");
	BOOST_CHECK_EQUAL(series.front().label, "Pool Light");
	BOOST_CHECK_EQUAL(series.front().count, 3);   // 2 legacy + 1 new, merged
}

//=============================================================================
// Lifecycle / maintenance guards (Flush, PurgeOld, Stop, Heartbeat, disabled).
//=============================================================================

BOOST_AUTO_TEST_CASE(Flush_EmptyBuffer_IsNoOp)
{
	boost::asio::io_context io;
	History::HistoryService service(io, *this, MemorySettings());
	service.Start();

	// Nothing buffered: Flush takes the empty-buffer early return and leaves the DB empty.
	BOOST_CHECK_NO_THROW(service.Flush());
	BOOST_CHECK(service.ListSeries().empty());
}

BOOST_AUTO_TEST_CASE(PurgeOld_RetentionZero_KeepsAllSamples)
{
	boost::asio::io_context io;
	History::HistoryService service(io, *this, MemorySettings());
	std::int64_t now = 1'000'000;
	service.SetClock([&now] { return now; });
	service.Start();

	// Retention 0 disables purging entirely (keep-forever), so PurgeOld is a no-op.
	Find<Kernel::PreferencesHub>()->HistoryRetentionDays = 0;

	service.RecordNumeric("temp/pool", "C", 20.0, /*is_heartbeat=*/true);
	now += 5;
	service.RecordNumeric("temp/pool", "C", 21.0, /*is_heartbeat=*/true);
	service.Flush();

	service.PurgeOld();

	auto series = service.ListSeries();
	BOOST_REQUIRE_EQUAL(series.size(), 1u);
	BOOST_CHECK_EQUAL(series.front().count, 2);   // nothing purged
}

BOOST_AUTO_TEST_CASE(Stop_AfterStart_FlushesCleanly)
{
	boost::asio::io_context io;
	History::HistoryService service(io, *this, MemorySettings());
	std::int64_t now = 10;
	service.SetClock([&now] { return now; });
	service.Start();

	service.RecordNumeric("temp/pool", "C", 20.0, /*is_heartbeat=*/true);

	// Stop flushes the outstanding buffer and tears down timers without throwing.
	BOOST_CHECK_NO_THROW(service.Stop());
}

BOOST_AUTO_TEST_CASE(Heartbeat_OnEmptyDataHub_RecordsNothing)
{
	boost::asio::io_context io;
	History::HistoryService service(io, *this, MemorySettings());
	std::int64_t now = 1'000;
	service.SetClock([&now] { return now; });
	service.Start();

	// With no temps/chemistry/chlorinator on the DataHub, SampleCurrentState takes every
	// "absent value" branch and records nothing.
	BOOST_CHECK_NO_THROW(service.Heartbeat());
	BOOST_CHECK(service.ListSeries().empty());
}

// The DataHub keeps its last values when the bus goes silent. The heartbeat must leave a
// gap for that time instead of storing them as fresh readings.
BOOST_AUTO_TEST_CASE(Heartbeat_SkippedWhileNoMessagesAreDecoded)
{
	enum class FakeMessageIds { Status };

	boost::asio::io_context io;
	History::HistoryService service(io, *this, MemorySettings());
	std::int64_t now = 1'000;
	service.SetClock([&now] { return now; });
	service.Start();

	Find<Kernel::DataHub>()->ORP(Kernel::ORP(650));   // change-driven sample
	auto statistics_hub = Find<Kernel::StatisticsHub>();

	const auto heartbeat_adds_sample = [&]()
	{
		const auto before = service.ListSeries().front().count;
		now += 300;
		service.Heartbeat();
		return service.ListSeries().front().count > before;
	};

	BOOST_REQUIRE_EQUAL(service.ListSeries().size(), 1u);

	++statistics_hub->MessageCounts[FakeMessageIds::Status];
	BOOST_CHECK(heartbeat_adds_sample());
	BOOST_CHECK(!heartbeat_adds_sample());   // bus silent since the previous heartbeat
	BOOST_CHECK(!heartbeat_adds_sample());

	++statistics_hub->MessageCounts[FakeMessageIds::Status];
	BOOST_CHECK(heartbeat_adds_sample());    // traffic resumed
}

// The daily timer never fires in an application that restarts every day, so Start() purges.
BOOST_AUTO_TEST_CASE(Start_PurgesSamplesBeyondRetention)
{
	boost::asio::io_context io;
	auto settings = MemorySettings();
	settings.db_path = (std::filesystem::temp_directory_path() / "aqualink_history_start_purge.db").string();
	std::filesystem::remove(settings.db_path);
	Find<Kernel::PreferencesHub>()->HistoryRetentionDays = 90;

	std::int64_t now = 1'000'000'000;
	{
		History::HistoryService service(io, *this, settings);
		service.SetClock([&now] { return now; });
		service.Start();
		service.RecordNumeric("temp/pool", "C", 10.0, true);
	}

	now += 100 * 86400;
	{
		History::HistoryService service(io, *this, settings);
		service.SetClock([&now] { return now; });
		service.Start();
		BOOST_CHECK_EQUAL(service.CountSamples("temp/pool", 0, now), 0);
	}

	std::filesystem::remove(settings.db_path);
}

BOOST_AUTO_TEST_CASE(Start_EmptyDbPath_StaysDisabled)
{
	boost::asio::io_context io;
	auto settings = MemorySettings();
	settings.db_path = "";   // disabled: no database is opened
	History::HistoryService service(io, *this, settings);

	BOOST_CHECK_NO_THROW(service.Start());

	// A disabled service silently drops samples and reports no series.
	BOOST_CHECK_NO_THROW(service.RecordNumeric("temp/pool", "C", 20.0, /*is_heartbeat=*/true));
	BOOST_CHECK(service.ListSeries().empty());
}

// The read API is safe to call on a never-Started service: with no open database
// SeriesExists / QuerySeries / ListSeries all take their `!m_Db` early returns.
BOOST_AUTO_TEST_CASE(ReadApi_BeforeStart_NoDb_ReturnsEmpty)
{
	boost::asio::io_context io;
	History::HistoryService service(io, *this, MemorySettings());

	// Never Started -> m_Db is null; every read takes the no-db guard.
	BOOST_CHECK(!service.SeriesExists("temp/pool"));
	BOOST_CHECK(service.ListSeries().empty());
	BOOST_CHECK(service.QuerySeries("temp/pool", 0, 100, 10).empty());
}

// QuerySeries rejects degenerate arguments before touching the database: a
// non-positive max_points and an inverted [from, to] window both return empty.
BOOST_AUTO_TEST_CASE(QuerySeries_InvalidArgs_ReturnEmpty)
{
	boost::asio::io_context io;
	History::HistoryService service(io, *this, MemorySettings());
	std::int64_t now = 0;
	service.SetClock([&now] { return now; });
	service.Start();

	// A real series exists, so only the argument guards can be responsible for the
	// empty result.
	service.RecordNumeric("temp/pool", "C", 20.0, /*is_heartbeat=*/true);
	service.Flush();

	BOOST_CHECK(service.QuerySeries("temp/pool", 0, 100, 0).empty());   // max_points <= 0
	BOOST_CHECK(service.QuerySeries("temp/pool", 0, 100, -5).empty());  // max_points <= 0
	BOOST_CHECK(service.QuerySeries("temp/pool", 100, 0, 10).empty());  // to < from
}

// max_points wider than the sampled span forces the bucket floor to 1 (the
// `bucket < 1` clamp), so every distinct timestamp becomes its own point.
BOOST_AUTO_TEST_CASE(QuerySeries_MaxPointsExceedsSpan_ClampsBucketToOne)
{
	boost::asio::io_context io;
	History::HistoryService service(io, *this, MemorySettings());
	std::int64_t now = 0;
	service.SetClock([&now] { return now; });
	service.Start();

	// Two samples one second apart; span=1, max_points=100 -> bucket=0 -> clamped to 1.
	now = 10;
	service.RecordNumeric("temp/pool", "C", 20.0, /*is_heartbeat=*/true);
	now = 11;
	service.RecordNumeric("temp/pool", "C", 21.0, /*is_heartbeat=*/true);

	auto points = service.QuerySeries("temp/pool", 10, 11, 100);
	BOOST_REQUIRE_EQUAL(points.size(), 2u);   // each ts is its own bucket
	BOOST_CHECK_EQUAL(points.front().value, 20.0);
	BOOST_CHECK_EQUAL(points.back().value, 21.0);
}

// A device that never carries a friendly label records via the empty-label branch
// of RecordDeviceState (no relabel, no legacy fold), storing a state series whose
// label column stays empty.
BOOST_AUTO_TEST_CASE(RecordDeviceState_EmptyLabel_NoLegacyFoldOrRelabel)
{
	boost::asio::io_context io;
	History::HistoryService service(io, *this, MemorySettings());
	std::int64_t now = 100;
	service.SetClock([&now] { return now; });
	service.Start();

	// Empty label -> the `!label.empty()` guards around relabel + legacy-fold are all
	// skipped; a single unlabelled state series results.
	service.RecordDeviceState("device/uuid-nolabel", "", 1.0);

	auto series = service.ListSeries();
	BOOST_REQUIRE_EQUAL(series.size(), 1u);
	BOOST_CHECK_EQUAL(series.front().key, "device/uuid-nolabel");
	BOOST_CHECK(series.front().label.empty());
	BOOST_CHECK_EQUAL(series.front().count, 1);
}

// The legacy-fold check runs at most once per legacy key per process: a second
// RecordDeviceState for the same device does not re-attempt the merge (the
// m_DeviceMergeChecked guard), and the series keeps accumulating.
BOOST_AUTO_TEST_CASE(RecordDeviceState_LegacyFoldCheckedOncePerKey)
{
	boost::asio::io_context io;
	History::HistoryService service(io, *this, MemorySettings());
	std::int64_t now = 100;
	service.SetClock([&now] { return now; });
	service.Start();

	// No legacy series exists, so the first fold attempt is a no-op; the second
	// recording re-enters with the merge already marked checked.
	service.RecordDeviceState("device/uuid-1", "Pool Light", 1.0);
	now += 5;
	service.RecordDeviceState("device/uuid-1", "Pool Light", 0.0);

	auto series = service.ListSeries();
	BOOST_REQUIRE_EQUAL(series.size(), 1u);
	BOOST_CHECK_EQUAL(series.front().key, "device/uuid-1");
	BOOST_CHECK_EQUAL(series.front().count, 2);
}

//=============================================================================
// OnConfigEvent: after Start() the service subscribes to the DataHub's
// ConfigUpdateSignal and records temperature / chemistry / device-state events.
// Driving the real DataHub setters exercises the event-dispatch branches and the
// StateToValue helper without touching the private OnConfigEvent directly.
//=============================================================================

BOOST_AUTO_TEST_CASE(OnConfigEvent_TemperatureEvent_RecordsPoolSpaAir)
{
	boost::asio::io_context io;
	History::HistoryService service(io, *this, MemorySettings());
	std::int64_t now = 5'000;
	service.SetClock([&now] { return now; });
	service.Start();

	auto data_hub = Find<Kernel::DataHub>();

	// Each distinct reading fans out a Temperature config event; OnConfigEvent
	// records the corresponding temp/<body> series (in Celsius).
	data_hub->PoolTemp(Kernel::Temperature::ConvertToTemperatureInCelsius(28.0));
	now += 100;
	data_hub->SpaTemp(Kernel::Temperature::ConvertToTemperatureInCelsius(36.0));
	now += 100;
	data_hub->AirTemp(Kernel::Temperature::ConvertToTemperatureInCelsius(19.0));

	auto series = service.ListSeries();
	bool saw_pool = false, saw_spa = false, saw_air = false;
	for (const auto& s : series)
	{
		if (s.key == "temp/pool") { saw_pool = true; }
		if (s.key == "temp/spa") { saw_spa = true; }
		if (s.key == "temp/air") { saw_air = true; }
	}
	BOOST_CHECK(saw_pool);
	BOOST_CHECK(saw_spa);
	BOOST_CHECK(saw_air);
}

BOOST_AUTO_TEST_CASE(OnConfigEvent_ChemistryEvent_RecordsPositiveValuesOnly)
{
	boost::asio::io_context io;
	History::HistoryService service(io, *this, MemorySettings());
	std::int64_t now = 6'000;
	service.SetClock([&now] { return now; });
	service.Start();

	auto data_hub = Find<Kernel::DataHub>();

	// A positive salt reading fans out a Chemistry event and is recorded; each
	// chemistry setter emits its own single-field event.
	data_hub->SaltLevel(3200.0 * Units::ppm);
	now += 100;
	data_hub->pH(Kernel::pH(7.4f));
	now += 100;
	data_hub->ORP(Kernel::ORP(720.0));

	auto series = service.ListSeries();
	bool saw_salt = false, saw_ph = false, saw_orp = false;
	for (const auto& s : series)
	{
		if (s.key == "chem/salt_ppm") { saw_salt = true; }
		if (s.key == "chem/ph") { saw_ph = true; }
		if (s.key == "chem/orp") { saw_orp = true; }
	}
	BOOST_CHECK(saw_salt);
	BOOST_CHECK(saw_ph);
	BOOST_CHECK(saw_orp);
}

BOOST_AUTO_TEST_CASE(OnConfigEvent_ButtonStateChange_RecordsDeviceStateWithStateValue)
{
	boost::asio::io_context io;
	History::HistoryService service(io, *this, MemorySettings());
	std::int64_t now = 7'000;
	service.SetClock([&now] { return now; });
	service.Start();

	auto data_hub = Find<Kernel::DataHub>();

	boost::uuids::string_generator gen;
	const auto button = gen("01234567-89ab-cdef-0123-456789abcdef");

	// "Running" maps (via StateToValue) to 1.0; a subsequent "Off" maps to 0.0.
	// The series is keyed on the button UUID and carries the friendly label.
	data_hub->EmitButtonStateChange(button, "Running", "Filter Pump");
	now += 100;
	data_hub->EmitButtonStateChange(button, "Off", "Filter Pump");

	auto series = service.ListSeries();
	BOOST_REQUIRE_EQUAL(series.size(), 1u);
	BOOST_CHECK_EQUAL(series.front().unit, "state");
	BOOST_CHECK_EQUAL(series.front().label, "Filter Pump");
	BOOST_CHECK_EQUAL(series.front().count, 2);

	// The recorded values are the StateToValue mapping (1.0 for Running, 0.0 for Off).
	auto points = service.QuerySeries(series.front().key, 0, now + 1, 100);
	BOOST_REQUIRE_EQUAL(points.size(), 2u);
	BOOST_CHECK_EQUAL(points.front().value, 1.0);
	BOOST_CHECK_EQUAL(points.back().value, 0.0);
}

//=============================================================================
// Pump readings: one labelled series per quantity, and a gap (not zeros) while the
// pump is not reporting.
//=============================================================================

BOOST_AUTO_TEST_CASE(PumpReadings_RecordOneSeriesPerQuantity_AndNothingWhenLost)
{
	boost::asio::io_context io;
	History::HistoryService service(io, *this, MemorySettings());
	std::int64_t now = 7'500;
	service.SetClock([&now] { return now; });
	service.Start();

	using namespace Kernel::AuxillaryTraitsTypes;
	auto data_hub = Find<Kernel::DataHub>();

	auto pump = std::make_shared<Kernel::AuxillaryDevice>();
	pump->AuxillaryTraits.Set(AuxillaryTypeTrait{}, AuxillaryTypes::Pump);
	pump->AuxillaryTraits.Set(LabelTrait{}, std::string{ "Main Pump" });
	pump->AuxillaryTraits.Set(PumpSpeedTrait{}, Kernel::PumpSpeeds::VariableSpeed);
	data_hub->Devices.Add(pump);

	data_hub->UpdatePumpReadings(pump, Kernel::PumpReadings{
		.RPM = uint16_t{ 2750 }, .PowerWatts = uint16_t{ 1456 }, .Flow = Kernel::FlowRate(60.0 * Units::gpm), .UpdatedAt = {} });
	now += 300;
	service.Heartbeat();

	// Not reporting: neither the event nor the heartbeat records anything.
	now += 300;
	data_hub->UpdatePumpReadings(pump, std::nullopt);
	service.Heartbeat();

	const auto series = service.ListSeries();
	BOOST_REQUIRE_EQUAL(series.size(), 3u);

	const std::string prefix = "pump/" + boost::uuids::to_string(pump->Id());
	const std::map<std::string, std::string> expected_units{ { prefix + "/rpm", "rpm" }, { prefix + "/power", "W" }, { prefix + "/flow", "gpm" } };
	for (const auto& entry : series)
	{
		BOOST_REQUIRE_MESSAGE(expected_units.contains(entry.key), "unexpected series " + entry.key);
		BOOST_CHECK_EQUAL(entry.unit, expected_units.at(entry.key));
		BOOST_CHECK_EQUAL(entry.label, "Main Pump");
		BOOST_CHECK_EQUAL(entry.count, 2);
	}

	const auto points = service.QuerySeries(prefix + "/rpm", 0, now, 100);
	BOOST_REQUIRE(!points.empty());
	BOOST_CHECK_EQUAL(points.front().value, 2750.0);
}

//=============================================================================
// Heartbeat -> SampleCurrentState reads current DataHub state; a chlorinator
// carrying a DutyCycleTrait records the swg/percent series.
//=============================================================================

BOOST_AUTO_TEST_CASE(Heartbeat_SamplesChlorinatorDutyCycle)
{
	boost::asio::io_context io;
	History::HistoryService service(io, *this, MemorySettings());
	std::int64_t now = 8'000;
	service.SetClock([&now] { return now; });
	service.Start();

	using namespace Kernel::AuxillaryTraitsTypes;
	auto data_hub = Find<Kernel::DataHub>();

	auto chlor = std::make_shared<Kernel::AuxillaryDevice>();
	chlor->AuxillaryTraits.Set(AuxillaryTypeTrait{}, AuxillaryTypes::Chlorinator);
	chlor->AuxillaryTraits.Set(LabelTrait{}, std::string{ "AquaPure" });
	chlor->AuxillaryTraits.Set(DutyCycleTrait{}, static_cast<std::uint8_t>(55));
	data_hub->Devices.Add(chlor);

	// The heartbeat bypasses the throttle and records the SWG duty cycle.
	service.Heartbeat();

	auto series = service.ListSeries();
	bool saw_swg = false;
	for (const auto& s : series)
	{
		if (s.key == "swg/percent")
		{
			saw_swg = true;
			BOOST_CHECK_EQUAL(s.unit, "%");
		}
	}
	BOOST_CHECK(saw_swg);
}

//=============================================================================
// Schema migration: Start() opening a pre-existing on-disk database created
// before the `label` column existed runs MigrateSchema, which probes
// table_info(series) and ALTERs in the missing column. An in-memory database
// cannot exercise this (it is recreated fresh each connection), so use a real
// temp file: seed the legacy schema through a raw SqliteDb, close it, then let
// the service reopen and migrate it.
//=============================================================================

BOOST_AUTO_TEST_CASE(Start_MigratesLegacyDbWithoutLabelColumn)
{
	// Unique temp path so the test never collides with a stale file.
	const auto db_path = (std::filesystem::temp_directory_path() /
		std::filesystem::path{ std::format("aqualink_history_migrate_{}.db",
			static_cast<std::uint64_t>(std::chrono::steady_clock::now().time_since_epoch().count())) }).string();

	std::filesystem::remove(db_path);   // ensure a clean start

	// Seed the pre-`label` schema through a raw connection, then close it so the
	// service can reopen the same file.
	{
		History::SqliteDb legacy(db_path);
		legacy.Exec(
			"CREATE TABLE series ("
			"  id INTEGER PRIMARY KEY,"
			"  key TEXT UNIQUE NOT NULL,"
			"  unit TEXT);"
			"CREATE TABLE samples ("
			"  series_id INTEGER NOT NULL REFERENCES series(id),"
			"  ts INTEGER NOT NULL,"
			"  value REAL NOT NULL);");
	}

	{
		boost::asio::io_context io;
		auto settings = MemorySettings();
		settings.db_path = db_path;
		History::HistoryService service(io, *this, settings);

		std::int64_t now = 100;
		service.SetClock([&now] { return now; });

		// Start() -> MigrateSchema() finds no `label` column and ALTERs it in.
		BOOST_CHECK_NO_THROW(service.Start());

		// Proof the column now exists: a labelled device series records and the
		// label round-trips through the migrated table.
		service.RecordDeviceState("device/uuid-migrated", "Pool Light", 1.0);

		auto series = service.ListSeries();
		BOOST_REQUIRE_EQUAL(series.size(), 1u);
		BOOST_CHECK_EQUAL(series.front().key, "device/uuid-migrated");
		BOOST_CHECK_EQUAL(series.front().label, "Pool Light");
		BOOST_CHECK_EQUAL(series.front().count, 1);

		service.Stop();
	}

	std::filesystem::remove(db_path);   // cleanup
}

//=============================================================================
// Alert history: one row for the whole life of an alert.
//=============================================================================

namespace
{
	constexpr auto NO_UPPER_BOUND = std::numeric_limits<std::int64_t>::max();
	using AlertState = History::HistoryService::AlertState;

	// A database file that outlives one HistoryService, for the restart tests.
	class TemporaryDb
	{
	public:
		TemporaryDb() :
			m_Path((std::filesystem::temp_directory_path() / std::format("aqualink_alerts_{}.db", std::chrono::steady_clock::now().time_since_epoch().count())).string())
		{
		}

		~TemporaryDb()
		{
			std::error_code ec;
			for (const char* suffix : { "", "-wal", "-shm" })
			{
				std::filesystem::remove(m_Path + suffix, ec);
			}
		}

		Options::History::HistorySettings Settings() const
		{
			auto settings = MemorySettings();
			settings.db_path = m_Path;
			return settings;
		}

	private:
		std::string m_Path;
	};
}

BOOST_AUTO_TEST_CASE(Alerts_RaiseUpdateAndClear_AreOneEvent)
{
	boost::asio::io_context io;
	History::HistoryService service(io, *this, MemorySettings());
	service.Start();

	service.RecordAlert("device_lost_comms", true, 1000, "No reply from: Light (0xf0)", { { "n", 1 } });
	service.RecordAlert("device_lost_comms", true, 1100, "No reply from: Light (0xf0), Pump (0x60)", { { "n", 2 } });

	auto events = service.ListAlerts(NO_UPPER_BOUND, 10);
	BOOST_REQUIRE_EQUAL(events.size(), 1u);
	BOOST_CHECK(AlertState::Raised == events[0].state);
	BOOST_CHECK_EQUAL(events[0].raised_ts, 1000);
	BOOST_CHECK(!events[0].cleared_ts.has_value());
	BOOST_CHECK_EQUAL(events[0].detail, "No reply from: Light (0xf0), Pump (0x60)");
	BOOST_CHECK_EQUAL(events[0].params.at("n").get<int>(), 2);

	service.RecordAlert("device_lost_comms", false, 1500, "All devices are responding", nlohmann::json::object());

	events = service.ListAlerts(NO_UPPER_BOUND, 10);
	BOOST_REQUIRE_EQUAL(events.size(), 1u);
	BOOST_CHECK(AlertState::Cleared == events[0].state);
	BOOST_CHECK_EQUAL(events[0].cleared_ts.value_or(0), 1500);
	// The text says why the alert was raised, so clearing it does not replace it.
	BOOST_CHECK_EQUAL(events[0].detail, "No reply from: Light (0xf0), Pump (0x60)");
}

BOOST_AUTO_TEST_CASE(Alerts_AreListedNewestFirstInPages)
{
	boost::asio::io_context io;
	History::HistoryService service(io, *this, MemorySettings());
	service.Start();

	for (std::int64_t ts = 1000; ts < 1005; ++ts)
	{
		service.RecordAlert("salt_low", true, ts, "low", nlohmann::json::object());
		service.RecordAlert("salt_low", false, ts, "ok", nlohmann::json::object());
	}

	auto page = service.ListAlerts(NO_UPPER_BOUND, 2);
	BOOST_REQUIRE_EQUAL(page.size(), 2u);
	BOOST_CHECK_EQUAL(page[0].raised_ts, 1004);
	BOOST_CHECK_EQUAL(page[1].raised_ts, 1003);

	page = service.ListAlerts(1003, 10);
	BOOST_REQUIRE_EQUAL(page.size(), 3u);
	BOOST_CHECK_EQUAL(page[0].raised_ts, 1002);
}

// The monitor evaluates every condition again after a restart. A fault that is still
// present continues its event; one that has gone has an end that nobody saw.
BOOST_AUTO_TEST_CASE(Alerts_OpenAtShutdown_ContinueOrEndUnknownAfterRestart)
{
	TemporaryDb db;
	boost::asio::io_context io;
	std::int64_t now = 10'000;

	{
		History::HistoryService service(io, *this, db.Settings());
		service.SetClock([&now] { return now; });
		service.Start();
		service.RecordAlert("salt_low", true, 9'000, "low", nlohmann::json::object());
		service.RecordAlert("service_mode", true, 9'500, "service", nlohmann::json::object());
	}

	now = 20'000;
	{
		History::HistoryService service(io, *this, db.Settings());
		service.SetClock([&now] { return now; });
		service.Start();
		service.RecordAlert("salt_low", true, 20'060, "still low", nlohmann::json::object());

		auto events = service.ListAlerts(NO_UPPER_BOUND, 10);
		BOOST_REQUIRE_EQUAL(events.size(), 2u);
		BOOST_CHECK_EQUAL(events[0].condition, "service_mode");
		BOOST_CHECK(AlertState::Unknown == events[0].state);
		BOOST_CHECK_EQUAL(events[1].condition, "salt_low");
		BOOST_CHECK(AlertState::Raised == events[1].state);
		BOOST_CHECK_EQUAL(events[1].raised_ts, 9'000);

		// Raised again long after the restart: a new fault, not the old one.
		service.RecordAlert("service_mode", true, 20'000 + History::HistoryService::ALERT_RESUME_SECONDS + 1, "service", nlohmann::json::object());
		events = service.ListAlerts(NO_UPPER_BOUND, 10);
		BOOST_REQUIRE_EQUAL(events.size(), 3u);
		BOOST_CHECK(AlertState::Raised == events[0].state);
		BOOST_CHECK(AlertState::Unknown == events[1].state);
	}
}

BOOST_AUTO_TEST_CASE(Alerts_PurgeRemovesOldEventsButKeepsOpenOnes)
{
	boost::asio::io_context io;
	History::HistoryService service(io, *this, MemorySettings());
	Find<Kernel::PreferencesHub>()->HistoryRetentionDays = 1;

	std::int64_t now = 1'000'000;
	service.SetClock([&now] { return now; });
	service.Start();

	service.RecordAlert("salt_low", true, now, "low", nlohmann::json::object());
	service.RecordAlert("service_mode", true, now, "service", nlohmann::json::object());
	service.RecordAlert("service_mode", false, now + 60, "left", nlohmann::json::object());

	now += 3 * 86400;
	service.PurgeOld();

	const auto events = service.ListAlerts(NO_UPPER_BOUND, 10);
	BOOST_REQUIRE_EQUAL(events.size(), 1u);
	BOOST_CHECK_EQUAL(events[0].condition, "salt_low");
}

BOOST_AUTO_TEST_SUITE_END()
