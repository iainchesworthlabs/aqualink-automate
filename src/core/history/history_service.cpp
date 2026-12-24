#include <algorithm>
#include <cctype>
#include <chrono>
#include <cmath>
#include <format>
#include <utility>

#include <boost/uuid/uuid_io.hpp>

#include "history/history_service.h"
#include "history/sqlite_db.h"
#include "kernel/auxillary_traits/auxillary_traits_types.h"
#include "kernel/data_hub.h"
#include "kernel/hub_events/data_hub_config_event.h"
#include "kernel/hub_events/data_hub_config_event_button_state_change.h"
#include "kernel/hub_events/data_hub_config_event_chemistry.h"
#include "kernel/hub_events/data_hub_config_event_temperature.h"
#include "kernel/hub_locator.h"
#include "kernel/preferences_hub.h"
#include "kernel/statistics_hub.h"
#include "logging/logging.h"
#include "utility/slugify.h"

using namespace AqualinkAutomate::Logging;

namespace AqualinkAutomate::History
{
	namespace
	{
		std::int64_t SystemClockSeconds()
		{
			return std::chrono::duration_cast<std::chrono::seconds>(
				std::chrono::system_clock::now().time_since_epoch()).count();
		}

		// A device button is "active" (1.0) when its status reads on/running/etc.
		double StateToValue(std::string_view status)
		{
			std::string lower;
			lower.reserve(status.size());
			for (const char c : status) { lower.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c)))); }
			return (lower == "on" || lower == "running" || lower == "enabled" || lower == "heating") ? 1.0 : 0.0;
		}

		bool IsOn(double state)
		{
			return state >= 0.5;
		}
	}
	// unnamed namespace

	HistoryService::HistoryService(boost::asio::io_context& io_context, Kernel::HubLocator& hub_locator, const Options::History::HistorySettings& settings) :
		m_Settings(settings),
		m_DataHub(hub_locator.Find<Kernel::DataHub>()),
		m_PreferencesHub(hub_locator.Find<Kernel::PreferencesHub>()),
		m_StatisticsHub(hub_locator.Find<Kernel::StatisticsHub>()),
		m_Clock(SystemClockSeconds),
		m_FlushTimer(io_context),
		m_HeartbeatTimer(io_context),
		m_PurgeTimer(io_context)
	{
	}

	HistoryService::~HistoryService()
	{
		// Stop() flushes and tears down timers/connections; a storage error must
		// never escape a destructor, so swallow anything that slips past its own
		// internal guards.
		try { Stop(); } catch (...) { /* nothing may escape a destructor */ }  // NOSONAR(cpp:S1048) — destructor boundary: cleanup must not throw
	}

	void HistoryService::Start()
	{
		if (m_Running || m_Settings.db_path.empty())
		{
			return;
		}

		m_Db = std::make_unique<SqliteDb>(m_Settings.db_path);

		// WAL + NORMAL keeps writes off the fsync-per-commit path so the buffered
		// flush below never stalls the main loop.
		m_Db->Exec("PRAGMA journal_mode=WAL;");
		m_Db->Exec("PRAGMA synchronous=NORMAL;");
		m_Db->Exec(
			"CREATE TABLE IF NOT EXISTS series ("
			"  id INTEGER PRIMARY KEY,"
			"  key TEXT UNIQUE NOT NULL,"
			"  unit TEXT,"
			"  label TEXT);"
			"CREATE TABLE IF NOT EXISTS samples ("
			"  series_id INTEGER NOT NULL REFERENCES series(id),"
			"  ts INTEGER NOT NULL,"
			"  value REAL NOT NULL);"
			"CREATE INDEX IF NOT EXISTS idx_samples_series_ts ON samples(series_id, ts);"
			"CREATE TABLE IF NOT EXISTS alert_events ("
			"  id INTEGER PRIMARY KEY,"
			"  condition TEXT NOT NULL,"
			"  raised_ts INTEGER NOT NULL,"
			"  cleared_ts INTEGER,"
			"  detail TEXT NOT NULL,"
			"  params TEXT NOT NULL);"
			"CREATE INDEX IF NOT EXISTS idx_alert_events_raised_ts ON alert_events(raised_ts);");

		// Bring a pre-existing database (created before the `label` column) up to date.
		MigrateSchema();

		m_StartTs = m_Clock();
		LoadInterruptedAlerts();

		m_Running = true;

		if (m_DataHub)
		{
			m_ConfigConn = m_DataHub->ConfigUpdateSignal.connect(
				[this](const std::shared_ptr<Kernel::DataHub_ConfigEvent>& event) { OnConfigEvent(event); });
		}

		// The purge timer first fires after 24 hours, so an application that restarts
		// daily would never purge without this one.
		PurgeOld();

		ScheduleFlush();
		ScheduleHeartbeat();
		SchedulePurge();

		LogInfo(Channel::Main, [this] { return std::format("History service started (db='{}', retention={}d)", m_Settings.db_path, m_Settings.retention_days); });
	}

	void HistoryService::Stop()
	{
		if (!m_Running)
		{
			return;
		}
		m_Running = false;

		m_ConfigConn.disconnect();
		m_FlushTimer.cancel();
		m_HeartbeatTimer.cancel();
		m_PurgeTimer.cancel();

		// Flush whatever is buffered so a clean shutdown loses nothing.
		try { Flush(); } catch (const std::exception& ex) { LogWarning(Channel::Main, [&ex] { return std::format("History flush on shutdown failed: {}", ex.what()); }); }  // NOSONAR(cpp:S1181) — boundary: shutdown/destructor path must not let a storage error propagate

		m_Db.reset();
	}

	void HistoryService::OnConfigEvent(const std::shared_ptr<Kernel::DataHub_ConfigEvent>& event)
	{
		if (!event)
		{
			return;
		}

		try
		{
			if (auto temp = std::dynamic_pointer_cast<Kernel::DataHub_ConfigEvent_Temperature>(event))
			{
				if (auto v = temp->PoolTemp(); v.has_value()) { RecordNumeric("temp/pool", "C", v->InCelsius().value()); }
				if (auto v = temp->SpaTemp(); v.has_value()) { RecordNumeric("temp/spa", "C", v->InCelsius().value()); }
				if (auto v = temp->AirTemp(); v.has_value()) { RecordNumeric("temp/air", "C", v->InCelsius().value()); }
			}
			else if (auto chem = std::dynamic_pointer_cast<Kernel::DataHub_ConfigEvent_Chemistry>(event))
			{
				if (auto v = chem->SaltLevel(); v.has_value() && v->value() > 0.0) { RecordNumeric("chem/salt_ppm", "ppm", v->value()); }
				if (auto v = chem->pH(); v.has_value() && static_cast<double>((*v)()) > 0.0) { RecordNumeric("chem/ph", "pH", static_cast<double>((*v)())); }
				if (auto v = chem->ORP(); v.has_value() && (*v)().value() > 0.0) { RecordNumeric("chem/orp", "mV", (*v)().value()); }
			}
			else if (auto button = std::dynamic_pointer_cast<Kernel::DataHub_ConfigEvent_ButtonStateChange>(event))
			{
				// Key on the button's stable UUID, not its (mutable) label: a device
				// that boots as "Aux5" and is renamed "Pool Light" once discovered
				// keeps a single series instead of spawning a second one.
				const std::string key = std::format("device/{}", boost::uuids::to_string(button->ButtonId()));
				RecordDeviceState(key, std::string{ button->Label() }, StateToValue(button->Status()));
			}
		}
		catch (const std::exception& ex)  // NOSONAR(cpp:S1181) — boundary: invoked as a boost::signals2 slot from DataHub emit on the main loop; must swallow all storage/alloc errors
		{
			LogWarning(Channel::Main, [&ex] { return std::format("History record from config event failed: {}", ex.what()); });
		}
	}

	void HistoryService::SampleCurrentState(bool is_heartbeat)
	{
		if (!m_DataHub)
		{
			return;
		}

		using namespace Kernel::AuxillaryTraitsTypes;

		if (auto v = m_DataHub->PoolTemp(); v.has_value()) { RecordNumeric("temp/pool", "C", v->InCelsius().value(), is_heartbeat); }
		if (auto v = m_DataHub->SpaTemp(); v.has_value()) { RecordNumeric("temp/spa", "C", v->InCelsius().value(), is_heartbeat); }
		if (auto v = m_DataHub->AirTemp(); v.has_value()) { RecordNumeric("temp/air", "C", v->InCelsius().value(), is_heartbeat); }

		if (const double salt = m_DataHub->SaltLevel().value(); salt > 0.0) { RecordNumeric("chem/salt_ppm", "ppm", salt, is_heartbeat); }
		if (const double orp = m_DataHub->ORP()().value(); orp > 0.0) { RecordNumeric("chem/orp", "mV", orp, is_heartbeat); }
		if (const auto ph = static_cast<double>(m_DataHub->pH()()); ph > 0.0) { RecordNumeric("chem/ph", "pH", ph, is_heartbeat); }

		if (auto chlorinators = m_DataHub->Chlorinators(); !chlorinators.empty())
		{
			if (auto duty = chlorinators.front()->AuxillaryTraits.TryGet(DutyCycleTrait{}); duty.has_value())
			{
				RecordNumeric("swg/percent", "%", static_cast<double>(duty.value()), is_heartbeat);
			}
		}
	}

	std::int64_t HistoryService::EnsureSeries(const std::string& key, const std::string& unit, const std::string& label)
	{
		if (const auto cached = m_SeriesIds.find(key); cached != m_SeriesIds.end())
		{
			// Known series — update the friendly label in place if it changed
			// (a device discovered after boot, e.g. "Aux5" -> "Pool Light").
			if (!label.empty() && m_SeriesLabels[key] != label)
			{
				SqliteStmt update(*m_Db, "UPDATE series SET label = ? WHERE key = ?");
				update.Bind(1, label);
				update.Bind(2, key);
				update.Step();
				m_SeriesLabels[key] = label;
			}
			return cached->second;
		}

		{
			SqliteStmt insert(*m_Db, "INSERT OR IGNORE INTO series(key, unit, label) VALUES(?, ?, ?)");
			insert.Bind(1, key);
			insert.Bind(2, unit);
			insert.Bind(3, label);
			insert.Step();
		}

		std::int64_t id = 0;
		{
			SqliteStmt select(*m_Db, "SELECT id FROM series WHERE key = ?");
			select.Bind(1, key);
			if (select.Step())
			{
				id = select.ColumnInt64(0);
			}
		}

		m_SeriesIds[key] = id;
		if (!label.empty()) { m_SeriesLabels[key] = label; }
		return id;
	}

	void HistoryService::MigrateSchema()
	{
		if (!m_Db)
		{
			return;
		}

		// Add the `label` column to databases created before it existed. SQLite
		// has no "ADD COLUMN IF NOT EXISTS", so probe the table and ALTER only when
		// the column is absent.
		try
		{
			bool has_label = false;
			{
				SqliteStmt info(*m_Db, "PRAGMA table_info(series)");
				while (info.Step())
				{
					if (info.ColumnText(1) == "label") { has_label = true; break; }
				}
			}
			if (!has_label)
			{
				m_Db->Exec("ALTER TABLE series ADD COLUMN label TEXT");
			}
		}
		catch (const std::exception& ex)  // NOSONAR(cpp:S1181) — boundary: a schema-migration failure must not abort Start(); the service degrades to not recording rather than taking down bootstrap
		{
			LogWarning(Channel::Main, [&ex] { return std::format("History schema migration failed: {}", ex.what()); });
		}
	}

	void HistoryService::MergeLegacyDeviceSeries(const std::string& legacy_key, std::int64_t target_id)
	{
		// Find the legacy label-keyed series, if any.
		std::int64_t legacy_id = 0;
		{
			SqliteStmt select(*m_Db, "SELECT id FROM series WHERE key = ?");
			select.Bind(1, legacy_key);
			if (!select.Step())
			{
				return;   // no legacy series for this label — nothing to fold
			}
			legacy_id = select.ColumnInt64(0);
		}

		if (legacy_id == target_id)
		{
			return;
		}

		// Re-point the legacy samples onto the canonical (UUID) series, then drop
		// the now-empty legacy series row, in one transaction.
		SqliteTransaction txn(*m_Db);
		{
			SqliteStmt repoint(*m_Db, "UPDATE samples SET series_id = ? WHERE series_id = ?");
			repoint.Bind(1, target_id);
			repoint.Bind(2, legacy_id);
			repoint.Step();
		}
		{
			SqliteStmt drop(*m_Db, "DELETE FROM series WHERE id = ?");
			drop.Bind(1, legacy_id);
			drop.Step();
		}
		txn.Commit();

		// Forget any cached state for the now-deleted legacy key.
		m_SeriesIds.erase(legacy_key);
		m_SeriesLabels.erase(legacy_key);
		m_LastSampleTs.erase(legacy_key);

		LogInfo(Channel::Main, [&legacy_key] { return std::format("History merged legacy device series '{}' into the UUID-keyed series", legacy_key); });
	}

	void HistoryService::RecordNumeric(const std::string& key, const std::string& unit, double value, bool is_heartbeat)
	{
		if (!m_Running || !m_Db)
		{
			return;
		}

		const std::int64_t now = m_Clock();

		// Change-driven samples are throttled to bound the row rate; the periodic
		// heartbeat bypasses the throttle so steady state still produces points.
		if (!is_heartbeat)
		{
			if (auto it = m_LastSampleTs.find(key); it != m_LastSampleTs.end() && (now - it->second) < MIN_SAMPLE_INTERVAL_SECONDS)
			{
				return;
			}
		}

		try
		{
			const std::int64_t series_id = EnsureSeries(key, unit);
			m_Buffer.emplace_back(series_id, now, value);
			m_LastSampleTs[key] = now;
		}
		catch (const std::exception& ex)  // NOSONAR(cpp:S1181) — boundary: reachable from asio heartbeat/flush completion handlers and the DataHub signal slot; a storage/alloc error must never propagate into the main loop
		{
			LogWarning(Channel::Main, [&key, &ex] { return std::format("History RecordNumeric('{}') failed: {}", key, ex.what()); });
		}
	}

	void HistoryService::RecordState(const std::string& key, double value)
	{
		if (!m_Running || !m_Db)
		{
			return;
		}

		try
		{
			const std::int64_t series_id = EnsureSeries(key, std::string{ STATE_UNIT });
			m_Buffer.emplace_back(series_id, m_Clock(), value);
			m_LastSampleTs[key] = m_Clock();
		}
		catch (const std::exception& ex)  // NOSONAR(cpp:S1181) — boundary: storage-write path must swallow all storage/alloc errors so a hiccup never takes down the main loop
		{
			LogWarning(Channel::Main, [&key, &ex] { return std::format("History RecordState('{}') failed: {}", key, ex.what()); });
		}
	}

	void HistoryService::RecordDeviceState(const std::string& key, const std::string& label, double value)
	{
		if (!m_Running || !m_Db)
		{
			return;
		}

		try
		{
			const std::int64_t series_id = EnsureSeries(key, std::string{ STATE_UNIT }, label);

			// One-time fold of any legacy label-keyed series (`device/<slug>/state`,
			// the pre-UUID scheme) into this canonical series. Runs at most once per
			// observed label so the cost is a single lookup per device per process.
			if (!label.empty())
			{
				const std::string legacy_key = std::format("device/{}/state", Utility::Slugify(label));
				if (legacy_key != key && m_DeviceMergeChecked.insert(legacy_key).second)
				{
					MergeLegacyDeviceSeries(legacy_key, series_id);
				}
			}

			m_Buffer.emplace_back(series_id, m_Clock(), value);
			m_LastSampleTs[key] = m_Clock();
		}
		catch (const std::exception& ex)  // NOSONAR(cpp:S1181) — boundary: reached from the DataHub signal slot; a storage/alloc error (incl. the legacy-series merge) must never propagate into the main loop
		{
			LogWarning(Channel::Main, [&key, &ex] { return std::format("History RecordDeviceState('{}') failed: {}", key, ex.what()); });
		}
	}

	void HistoryService::Flush()
	{
		if (!m_Db || m_Buffer.empty())
		{
			return;
		}

		try
		{
			SqliteTransaction txn(*m_Db);
			SqliteStmt insert(*m_Db, "INSERT INTO samples(series_id, ts, value) VALUES(?, ?, ?)");
			for (const auto& sample : m_Buffer)
			{
				insert.Reset();
				insert.Bind(1, sample.series_id);
				insert.Bind(2, sample.ts);
				insert.Bind(3, sample.value);
				insert.Step();
			}
			txn.Commit();
			m_Buffer.clear();
		}
		catch (const std::exception& ex)  // NOSONAR(cpp:S1181) — boundary: invoked from the asio flush-timer completion handler; retain the buffer and swallow all storage/alloc errors so the main loop survives
		{
			LogWarning(Channel::Main, [&ex] { return std::format("History flush failed (retaining buffer): {}", ex.what()); });
		}
	}

	void HistoryService::PurgeOld()
	{
		// Read retention LIVE from preferences (seeded from the CLI at boot).
		const std::uint32_t retention_days = m_PreferencesHub ? m_PreferencesHub->HistoryRetentionDays : m_Settings.retention_days;

		if (!m_Db || retention_days == 0)
		{
			return;
		}

		try
		{
			const std::int64_t cutoff = m_Clock() - (static_cast<std::int64_t>(retention_days) * 86400);
			SqliteStmt del(*m_Db, "DELETE FROM samples WHERE ts < ?");
			del.Bind(1, cutoff);
			del.Step();

			// An alert that is still raised stays, however old it is. So does one that can
			// still continue after a restart.
			std::string open_ids;
			const auto keep = [&open_ids](const auto& alerts)
				{
					for (const auto& [condition, id] : alerts)
					{
						open_ids += std::format("{}{}", open_ids.empty() ? "" : ",", id);
					}
				};
			keep(m_OpenAlerts);
			if ((m_Clock() - m_StartTs) <= ALERT_RESUME_SECONDS)
			{
				keep(m_InterruptedAlerts);
			}
			SqliteStmt del_alerts(*m_Db, std::format("DELETE FROM alert_events WHERE COALESCE(cleared_ts, raised_ts) < ? AND id NOT IN ({})", open_ids));
			del_alerts.Bind(1, cutoff);
			del_alerts.Step();
		}
		catch (const std::exception& ex)  // NOSONAR(cpp:S1181) — boundary: invoked from the asio purge-timer completion handler; a storage/alloc error must never propagate into the main loop
		{
			LogWarning(Channel::Main, [&ex] { return std::format("History retention purge failed: {}", ex.what()); });
		}
	}

	void HistoryService::Heartbeat()
	{
		// The hubs keep the last known values after the bus goes silent. Recording them
		// would store an outage as flat, normal-looking readings, so leave a gap when no
		// message has been decoded since the previous heartbeat.
		if (m_StatisticsHub)
		{
			const std::uint64_t message_count = m_StatisticsHub->TotalMessageCount();
			if (std::exchange(m_LastHeartbeatMessageCount, message_count) == message_count)
			{
				LogDebug(Channel::Main, "History heartbeat skipped: no message decoded since the previous heartbeat");
				return;
			}
		}

		SampleCurrentState(/*is_heartbeat=*/true);
	}

	std::vector<HistoryService::SeriesInfo> HistoryService::ListSeries()
	{
		std::vector<SeriesInfo> result;
		if (!m_Db)
		{
			return result;
		}

		Flush();

		SqliteStmt stmt(*m_Db,
			"SELECT s.key, s.unit, s.label, MIN(sm.ts), MAX(sm.ts), COUNT(*), "
			"(SELECT value FROM samples WHERE series_id = s.id ORDER BY ts DESC, rowid DESC LIMIT 1) "
			"FROM series s JOIN samples sm ON sm.series_id = s.id "
			"GROUP BY s.id ORDER BY s.key");
		while (stmt.Step())
		{
			SeriesInfo info;
			info.key = stmt.ColumnText(0);
			info.unit = stmt.ColumnText(1);
			info.label = stmt.ColumnText(2);   // empty for analog series / NULL rows
			info.first_ts = stmt.ColumnInt64(3);
			info.last_ts = stmt.ColumnInt64(4);
			info.count = stmt.ColumnInt64(5);
			info.last_value = stmt.ColumnDouble(6);
			result.push_back(std::move(info));
		}
		return result;
	}

	bool HistoryService::SeriesExists(const std::string& key)
	{
		if (!m_Db)
		{
			return false;
		}
		SqliteStmt stmt(*m_Db, "SELECT 1 FROM series WHERE key = ? LIMIT 1");
		stmt.Bind(1, key);
		return stmt.Step();
	}

	std::vector<HistoryService::Point> HistoryService::QuerySeries(const std::string& key, std::int64_t from, std::int64_t to, int max_points)
	{
		std::vector<Point> result;
		if (!m_Db || max_points <= 0 || to < from)
		{
			return result;
		}

		Flush();

		// Bucket width (seconds) so the result has at most ~max_points buckets.
		const std::int64_t span = (to - from);
		std::int64_t bucket = span / max_points;
		if (bucket < 1) { bucket = 1; }

		// Time-bucket mean: floor each ts to its bucket and average the values.
		SqliteStmt stmt(*m_Db,
			"SELECT (sm.ts / ?) * ? AS bucket, AVG(sm.value) "
			"FROM samples sm JOIN series s ON s.id = sm.series_id "
			"WHERE s.key = ? AND sm.ts >= ? AND sm.ts <= ? "
			"GROUP BY bucket ORDER BY bucket");
		stmt.Bind(1, bucket);
		stmt.Bind(2, bucket);
		stmt.Bind(3, key);
		stmt.Bind(4, from);
		stmt.Bind(5, to);

		while (stmt.Step())
		{
			result.push_back(Point{ stmt.ColumnInt64(0), stmt.ColumnDouble(1) });
		}
		return result;
	}

	std::optional<HistoryService::Summary> HistoryService::SummariseSeries(const std::string& key, std::int64_t from, std::int64_t to)
	{
		if (!m_Db)
		{
			return std::nullopt;
		}

		Flush();

		SqliteStmt stmt(*m_Db,
			"SELECT COUNT(*), MIN(sm.value), MAX(sm.value), AVG(sm.value) "
			"FROM samples sm JOIN series s ON s.id = sm.series_id "
			"WHERE s.key = ? AND sm.ts >= ? AND sm.ts <= ?");
		stmt.Bind(1, key);
		stmt.Bind(2, from);
		stmt.Bind(3, to);
		if (!stmt.Step() || 0 == stmt.ColumnInt64(0))
		{
			return std::nullopt;
		}
		return Summary{ .min = stmt.ColumnDouble(1), .max = stmt.ColumnDouble(2), .avg = stmt.ColumnDouble(3) };
	}

	HistoryService::StateWindow HistoryService::QueryStates(const std::string& key, std::int64_t from, std::int64_t to, int max_points)
	{
		StateWindow window;
		if (!m_Db || max_points <= 0 || to < from)
		{
			return window;
		}

		Flush();

		{
			SqliteStmt before(*m_Db,
				"SELECT sm.value FROM samples sm JOIN series s ON s.id = sm.series_id "
				"WHERE s.key = ? AND sm.ts < ? ORDER BY sm.ts DESC, sm.rowid DESC LIMIT 1");
			before.Bind(1, key);
			before.Bind(2, from);
			if (before.Step())
			{
				window.initial = before.ColumnDouble(0);
			}
		}

		// The state can be recorded again without a change (after a restart, for example),
		// so keep only the samples that differ from the one before.
		std::optional<double> current = window.initial;
		std::int64_t current_since = from;
		{
			SqliteStmt stmt(*m_Db,
				"SELECT sm.ts, sm.value FROM samples sm JOIN series s ON s.id = sm.series_id "
				"WHERE s.key = ? AND sm.ts >= ? AND sm.ts <= ? ORDER BY sm.ts, sm.rowid");
			stmt.Bind(1, key);
			stmt.Bind(2, from);
			stmt.Bind(3, to);
			while (stmt.Step())
			{
				const Point point{ stmt.ColumnInt64(0), stmt.ColumnDouble(1) };
				if (current.has_value() && (IsOn(current.value()) == IsOn(point.value)))
				{
					continue;
				}
				if (current.has_value() && IsOn(current.value()))
				{
					window.on_seconds += (point.ts - current_since);
				}
				current = point.value;
				current_since = point.ts;
				window.transitions.push_back(point);
			}
		}
		if (current.has_value() && IsOn(current.value()))
		{
			// The state holds until the end of the window, but the future is not known yet.
			window.on_seconds += std::max<std::int64_t>(0, std::min(to, m_Clock()) - current_since);
		}

		if (std::cmp_greater(window.transitions.size(), max_points))
		{
			// Every pause that stays is at least this long, and each accounts for two
			// transitions, so the result fits in max_points.
			const std::int64_t shortest_pause = ((2 * (to - from)) / max_points) + 1;
			std::vector<Point> merged;
			for (const auto& point : window.transitions)
			{
				if (IsOn(point.value) && !merged.empty() && ((point.ts - merged.back().ts) < shortest_pause))
				{
					merged.pop_back();
				}
				else
				{
					merged.push_back(point);
				}
			}
			window.transitions = std::move(merged);
		}
		return window;
	}

	std::optional<HistoryService::SeriesInfo> HistoryService::FindSeries(const std::string& key)
	{
		if (!m_Db)
		{
			return std::nullopt;
		}

		SqliteStmt stmt(*m_Db, "SELECT unit, label FROM series WHERE key = ?");
		stmt.Bind(1, key);
		if (!stmt.Step())
		{
			return std::nullopt;
		}

		SeriesInfo info;
		info.key = key;
		info.unit = stmt.ColumnText(0);
		info.label = stmt.ColumnText(1);
		return info;
	}

	std::int64_t HistoryService::CountSamples(const std::string& key, std::int64_t from, std::int64_t to)
	{
		if (!m_Db)
		{
			return 0;
		}

		Flush();

		SqliteStmt stmt(*m_Db,
			"SELECT COUNT(*) FROM samples sm JOIN series s ON s.id = sm.series_id "
			"WHERE s.key = ? AND sm.ts >= ? AND sm.ts <= ?");
		stmt.Bind(1, key);
		stmt.Bind(2, from);
		stmt.Bind(3, to);
		return stmt.Step() ? stmt.ColumnInt64(0) : 0;
	}

	void HistoryService::VisitSamples(const std::string& key, std::int64_t from, std::int64_t to, const std::function<void(const Point&)>& visit)
	{
		if (!m_Db)
		{
			return;
		}

		Flush();

		SqliteStmt stmt(*m_Db,
			"SELECT sm.ts, sm.value FROM samples sm JOIN series s ON s.id = sm.series_id "
			"WHERE s.key = ? AND sm.ts >= ? AND sm.ts <= ? ORDER BY sm.ts, sm.rowid");
		stmt.Bind(1, key);
		stmt.Bind(2, from);
		stmt.Bind(3, to);
		while (stmt.Step())
		{
			visit(Point{ stmt.ColumnInt64(0), stmt.ColumnDouble(1) });
		}
	}

	void HistoryService::LoadInterruptedAlerts()
	{
		m_OpenAlerts.clear();
		m_InterruptedAlerts.clear();

		// Only the newest row of a condition can continue. An older open row is from an
		// earlier restart after which the condition was not raised again.
		SqliteStmt stmt(*m_Db,
			"SELECT condition, id FROM alert_events WHERE cleared_ts IS NULL "
			"AND id IN (SELECT MAX(id) FROM alert_events GROUP BY condition)");
		while (stmt.Step())
		{
			m_InterruptedAlerts.insert_or_assign(stmt.ColumnText(0), stmt.ColumnInt64(1));
		}
	}

	void HistoryService::RecordAlert(const std::string& condition, bool raised, std::int64_t ts, const std::string& detail, const nlohmann::json& params)
	{
		if (!m_Running || !m_Db)
		{
			return;
		}

		try
		{
			const auto open = m_OpenAlerts.find(condition);

			if (!raised)
			{
				if (open != m_OpenAlerts.end())
				{
					SqliteStmt update(*m_Db, "UPDATE alert_events SET cleared_ts = ? WHERE id = ?");
					update.Bind(1, ts);
					update.Bind(2, open->second);
					update.Step();
					m_OpenAlerts.erase(open);
				}
				return;
			}

			std::optional<std::int64_t> row_id;
			if (open != m_OpenAlerts.end())
			{
				row_id = open->second;
			}
			else if (auto interrupted = m_InterruptedAlerts.extract(condition); !interrupted.empty() && ((ts - m_StartTs) <= ALERT_RESUME_SECONDS))
			{
				row_id = interrupted.mapped();
			}

			if (row_id.has_value())
			{
				SqliteStmt update(*m_Db, "UPDATE alert_events SET detail = ?, params = ? WHERE id = ?");
				update.Bind(1, detail);
				update.Bind(2, params.dump());
				update.Bind(3, row_id.value());
				update.Step();
			}
			else
			{
				SqliteStmt insert(*m_Db, "INSERT INTO alert_events(condition, raised_ts, detail, params) VALUES(?, ?, ?, ?)");
				insert.Bind(1, condition);
				insert.Bind(2, ts);
				insert.Bind(3, detail);
				insert.Bind(4, params.dump());
				insert.Step();
				row_id = m_Db->LastInsertRowId();
			}

			m_OpenAlerts.insert_or_assign(condition, row_id.value());
		}
		catch (const std::exception& ex)  // NOSONAR(cpp:S1181) — boundary: called from the alert sinks on the main loop; a storage/alloc error must not stop the other sinks
		{
			LogWarning(Channel::Main, [&condition, &ex] { return std::format("History RecordAlert('{}') failed: {}", condition, ex.what()); });
		}
	}

	std::vector<HistoryService::AlertEvent> HistoryService::ListAlerts(std::int64_t before, int limit)
	{
		std::vector<AlertEvent> result;
		if (!m_Db || limit <= 0)
		{
			return result;
		}

		SqliteStmt stmt(*m_Db,
			"SELECT id, condition, raised_ts, cleared_ts IS NOT NULL, cleared_ts, detail, params "
			"FROM alert_events WHERE raised_ts < ? ORDER BY raised_ts DESC, id DESC LIMIT ?");
		stmt.Bind(1, before);
		stmt.Bind(2, static_cast<std::int64_t>(limit));

		while (stmt.Step())
		{
			AlertEvent event;
			event.condition = stmt.ColumnText(1);
			event.raised_ts = stmt.ColumnInt64(2);
			if (0 != stmt.ColumnInt64(3))
			{
				event.cleared_ts = stmt.ColumnInt64(4);
				event.state = AlertState::Cleared;
			}
			else
			{
				const auto open = m_OpenAlerts.find(event.condition);
				const bool is_open = (open != m_OpenAlerts.end()) && (open->second == stmt.ColumnInt64(0));
				event.state = is_open ? AlertState::Raised : AlertState::Unknown;
			}
			event.detail = stmt.ColumnText(5);
			event.params = nlohmann::json::parse(stmt.ColumnText(6), nullptr, /*allow_exceptions=*/false);
			if (!event.params.is_object())
			{
				event.params = nlohmann::json::object();
			}
			result.push_back(std::move(event));
		}
		return result;
	}

	void HistoryService::ScheduleFlush()
	{
		if (!m_Running) { return; }
		m_FlushTimer.expires_after(std::chrono::seconds(std::max<std::uint32_t>(1, m_Settings.flush_seconds)));
		m_FlushTimer.async_wait([this](const boost::system::error_code& ec)
		{
			if (ec || !m_Running) { return; }
			Flush();
			ScheduleFlush();
		});
	}

	void HistoryService::ScheduleHeartbeat()
	{
		if (!m_Running) { return; }
		m_HeartbeatTimer.expires_after(std::chrono::seconds(HEARTBEAT_SECONDS));
		m_HeartbeatTimer.async_wait([this](const boost::system::error_code& ec)
		{
			if (ec || !m_Running) { return; }
			Heartbeat();
			ScheduleHeartbeat();
		});
	}

	void HistoryService::SchedulePurge()
	{
		if (!m_Running) { return; }
		// Daily.
		m_PurgeTimer.expires_after(std::chrono::hours(24));
		m_PurgeTimer.async_wait([this](const boost::system::error_code& ec)
		{
			if (ec || !m_Running) { return; }
			PurgeOld();
			SchedulePurge();
		});
	}

}
// namespace AqualinkAutomate::History
