#include <algorithm>
#include <cctype>
#include <chrono>
#include <cmath>
#include <format>
#include <source_location>
#include <utility>

#include <boost/uuid/uuid_io.hpp>

#include "history/history_service.h"
#include "history/sqlite_db.h"
#include "kernel/auxillary_traits/auxillary_traits_types.h"
#include "kernel/data_hub.h"
#include "kernel/hub_events/data_hub_config_event.h"
#include "kernel/hub_events/data_hub_config_event_button_state_change.h"
#include "kernel/hub_events/data_hub_config_event_chemistry.h"
#include "kernel/hub_events/data_hub_config_event_pump_readings.h"
#include "kernel/hub_events/data_hub_config_event_temperature.h"
#include "kernel/hub_locator.h"
#include "kernel/preferences_hub.h"
#include "kernel/statistics_hub.h"
#include "logging/logging.h"
#include "profiling/factories/profiling_unit_factory.h"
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

		constexpr std::int64_t FloorTo(std::int64_t ts, std::int64_t step)
		{
			return (ts / step) * step;
		}

		constexpr auto META_SUMMARISED_TO = "summarised_to";
		constexpr auto META_PURGED_TO = "purged_to";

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
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("HistoryService::Start", std::source_location::current());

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
			"CREATE INDEX IF NOT EXISTS idx_alert_events_raised_ts ON alert_events(raised_ts);"
			"CREATE TABLE IF NOT EXISTS hourly_readings ("
			"  series_id INTEGER NOT NULL REFERENCES series(id),"
			"  hour INTEGER NOT NULL,"
			"  count INTEGER NOT NULL,"
			"  min REAL NOT NULL,"
			"  max REAL NOT NULL,"
			"  avg REAL NOT NULL,"
			"  PRIMARY KEY (series_id, hour)) WITHOUT ROWID;"
			"CREATE TABLE IF NOT EXISTS hourly_states ("
			"  series_id INTEGER NOT NULL REFERENCES series(id),"
			"  hour INTEGER NOT NULL,"
			"  count INTEGER NOT NULL,"
			"  on_seconds INTEGER NOT NULL,"
			"  PRIMARY KEY (series_id, hour)) WITHOUT ROWID;"
			"CREATE TABLE IF NOT EXISTS meta (key TEXT PRIMARY KEY, value INTEGER NOT NULL) WITHOUT ROWID;");

		// Bring a pre-existing database (created before the `label` column) up to date.
		MigrateSchema();

		m_StartTs = m_Clock();
		m_SummarisedTo = LoadMeta(META_SUMMARISED_TO, 0);
		m_PurgedTo = LoadMeta(META_PURGED_TO, 0);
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
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("HistoryService::OnConfigEvent", std::source_location::current());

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
			else if (auto pump = std::dynamic_pointer_cast<Kernel::DataHub_ConfigEvent_PumpReadings>(event))
			{
				RecordPumpReadings(pump->DeviceId(), std::string{ pump->Label() }, pump->Readings());
			}
		}
		catch (const std::exception& ex)  // NOSONAR(cpp:S1181) — boundary: invoked as a boost::signals2 slot from DataHub emit on the main loop; must swallow all storage/alloc errors
		{
			LogWarning(Channel::Main, [&ex] { return std::format("History record from config event failed: {}", ex.what()); });
		}
	}

	void HistoryService::SampleCurrentState(bool is_heartbeat)
	{
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("HistoryService::SampleCurrentState", std::source_location::current());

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

		for (const auto& pump : m_DataHub->Pumps())
		{
			const std::string label = pump->AuxillaryTraits.TryGet(LabelTrait{}).value_or(std::string{});
			RecordPumpReadings(pump->Id(), label, pump->AuxillaryTraits.TryGet(PumpReadingsTrait{}), is_heartbeat);
		}
	}

	void HistoryService::RecordPumpReadings(const boost::uuids::uuid& device_id, const std::string& label, const std::optional<Kernel::PumpReadings>& readings, bool is_heartbeat)
	{
		// No readings means the pump is not reporting; leave a gap instead of recording zeros.
		if (!readings.has_value())
		{
			return;
		}

		// Keyed on the device's UUID, like the runtime series, so a relabelled pump keeps its history.
		const std::string prefix = std::format("pump/{}", boost::uuids::to_string(device_id));

		if (readings->RPM.has_value()) { RecordNumeric(prefix + "/rpm", "rpm", static_cast<double>(readings->RPM.value()), is_heartbeat, label); }
		if (readings->PowerWatts.has_value()) { RecordNumeric(prefix + "/power", "W", static_cast<double>(readings->PowerWatts.value()), is_heartbeat, label); }
		if (readings->Flow.has_value()) { RecordNumeric(prefix + "/flow", "gpm", readings->Flow->InGPM().value(), is_heartbeat, label); }
	}

	std::int64_t HistoryService::EnsureSeries(const std::string& key, const std::string& unit, const std::string& label)
	{
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("HistoryService::EnsureSeries", std::source_location::current());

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
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("HistoryService::MigrateSchema", std::source_location::current());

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

		// Re-point the legacy samples and summaries onto the canonical (UUID) series,
		// then drop the now-empty legacy series row, in one transaction.
		SqliteTransaction txn(*m_Db);
		{
			SqliteStmt repoint(*m_Db, "UPDATE samples SET series_id = ? WHERE series_id = ?");
			repoint.Bind(1, target_id);
			repoint.Bind(2, legacy_id);
			repoint.Step();
		}
		{
			// An hour that both series have keeps the canonical summary.
			SqliteStmt repoint(*m_Db, "UPDATE OR IGNORE hourly_states SET series_id = ? WHERE series_id = ?");
			repoint.Bind(1, target_id);
			repoint.Bind(2, legacy_id);
			repoint.Step();
			SqliteStmt drop_hours(*m_Db, "DELETE FROM hourly_states WHERE series_id = ?");
			drop_hours.Bind(1, legacy_id);
			drop_hours.Step();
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

	void HistoryService::RecordNumeric(const std::string& key, const std::string& unit, double value, bool is_heartbeat, const std::string& label)
	{
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("HistoryService::RecordNumeric", std::source_location::current());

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
			const std::int64_t series_id = EnsureSeries(key, unit, label);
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
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("HistoryService::RecordDeviceState", std::source_location::current());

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
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("HistoryService::Flush", std::source_location::current());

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
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("HistoryService::PurgeOld", std::source_location::current());

		// Read retention LIVE from preferences (seeded from the CLI at boot).
		const std::uint32_t retention_days = m_PreferencesHub ? m_PreferencesHub->HistoryRetentionDays : m_Settings.retention_days;

		if (!m_Db)
		{
			return;
		}

		RollUp();

		if (retention_days == 0)
		{
			return;
		}

		try
		{
			const std::int64_t cutoff = m_Clock() - (static_cast<std::int64_t>(retention_days) * 86400);

			// Purge whole hours that have a summary, so that each hour is either in the
			// samples or in the summaries. The last "on" sample of a device before the cutoff
			// stays, because it says that the device was on when the samples start.
			if (const std::int64_t samples_cutoff = std::min(FloorTo(cutoff, HOUR_SECONDS), m_SummarisedTo); samples_cutoff > 0)
			{
				SqliteTransaction txn(*m_Db);
				SqliteStmt del(*m_Db,
					"DELETE FROM samples WHERE ts < ?1 AND rowid NOT IN ("
					"  SELECT sm.rowid FROM series s JOIN samples sm ON sm.rowid = ("
					"    SELECT rowid FROM samples WHERE series_id = s.id AND ts < ?1 ORDER BY ts DESC, rowid DESC LIMIT 1)"
					"  WHERE s.unit = ?2 AND sm.value >= 0.5)");
				del.Bind(1, samples_cutoff);
				del.Bind(2, std::string{ STATE_UNIT });
				del.Step();

				const std::int64_t purged_to = std::max(m_PurgedTo, samples_cutoff);
				StoreMeta(META_PURGED_TO, purged_to);
				txn.Commit();
				m_PurgedTo = purged_to;
			}

			const std::int64_t summary_cutoff = m_Clock() - (static_cast<std::int64_t>(std::max(retention_days, m_Settings.summary_retention_days)) * 86400);
			for (const auto* table : { "hourly_readings", "hourly_states" })
			{
				SqliteStmt del_hours(*m_Db, std::format("DELETE FROM {} WHERE hour < ?", table));
				del_hours.Bind(1, summary_cutoff);
				del_hours.Step();
			}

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

	void HistoryService::RollUp()
	{
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("HistoryService::RollUp", std::source_location::current());

		if (!m_Db)
		{
			return;
		}

		// If the clock was set back, summarise again from the current hour onwards.
		const std::int64_t to = FloorTo(m_Clock(), HOUR_SECONDS);
		if (to == m_SummarisedTo)
		{
			return;
		}

		Flush();

		try
		{
			std::vector<SeriesRow> series;
			{
				SqliteStmt stmt(*m_Db, "SELECT id, unit FROM series");
				while (stmt.Step())
				{
					series.push_back(SeriesRow{ .id = stmt.ColumnInt64(0), .is_state = (STATE_UNIT == stmt.ColumnText(1)) });
				}
			}

			const std::int64_t from = std::min(m_SummarisedTo, to);

			SqliteTransaction txn(*m_Db);
			for (const auto& row : series)
			{
				if (row.is_state)
				{
					RollUpStates(row.id, from, to);
					continue;
				}
				SqliteStmt insert(*m_Db,
					"INSERT OR REPLACE INTO hourly_readings(series_id, hour, count, min, max, avg) "
					"SELECT series_id, (ts / 3600) * 3600 AS h, COUNT(*), MIN(value), MAX(value), AVG(value) "
					"FROM samples WHERE series_id = ? AND ts >= ? AND ts < ? GROUP BY h");
				insert.Bind(1, row.id);
				insert.Bind(2, from);
				insert.Bind(3, to);
				insert.Step();
			}
			StoreMeta(META_SUMMARISED_TO, to);
			txn.Commit();
			m_SummarisedTo = to;
		}
		catch (const std::exception& ex)  // NOSONAR(cpp:S1181) — boundary: reached from the asio purge-timer completion handler; a storage/alloc error must never propagate into the main loop
		{
			LogWarning(Channel::Main, [&ex] { return std::format("History hourly summary failed: {}", ex.what()); });
		}
	}

	void HistoryService::RollUpStates(std::int64_t series_id, std::int64_t from, std::int64_t to)
	{
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("HistoryService::RollUpStates", std::source_location::current());

		struct Hour
		{
			std::int64_t count{ 0 };
			std::int64_t on_seconds{ 0 };
		};
		std::map<std::int64_t, Hour> hours;

		const auto add_run = [&hours](std::int64_t run_from, std::int64_t run_to)
			{
				while (run_from < run_to)
				{
					const std::int64_t hour = FloorTo(run_from, HOUR_SECONDS);
					const std::int64_t part_to = std::min(run_to, hour + HOUR_SECONDS);
					hours[hour].on_seconds += (part_to - run_from);
					run_from = part_to;
				}
			};

		bool is_on = false;
		std::int64_t since = from;
		{
			SqliteStmt before(*m_Db, "SELECT value FROM samples WHERE series_id = ? AND ts < ? ORDER BY ts DESC, rowid DESC LIMIT 1");
			before.Bind(1, series_id);
			before.Bind(2, from);
			is_on = before.Step() && IsOn(before.ColumnDouble(0));
		}
		{
			SqliteStmt stmt(*m_Db, "SELECT ts, value FROM samples WHERE series_id = ? AND ts >= ? AND ts < ? ORDER BY ts, rowid");
			stmt.Bind(1, series_id);
			stmt.Bind(2, from);
			stmt.Bind(3, to);
			while (stmt.Step())
			{
				const std::int64_t ts = stmt.ColumnInt64(0);
				if (const bool now_on = IsOn(stmt.ColumnDouble(1)); now_on != is_on)
				{
					if (is_on)
					{
						add_run(since, ts);
					}
					is_on = now_on;
					since = ts;
					++hours[FloorTo(ts, HOUR_SECONDS)].count;
				}
			}
		}
		if (is_on)
		{
			add_run(since, to);
		}

		SqliteStmt insert(*m_Db, "INSERT OR REPLACE INTO hourly_states(series_id, hour, count, on_seconds) VALUES(?, ?, ?, ?)");
		for (const auto& [hour, summary] : hours)
		{
			insert.Reset();
			insert.Bind(1, series_id);
			insert.Bind(2, hour);
			insert.Bind(3, summary.count);
			insert.Bind(4, summary.on_seconds);
			insert.Step();
		}
	}

	std::int64_t HistoryService::SamplesFrom(std::int64_t from, std::int64_t to)
	{
		if ((to - from) <= SUMMARY_SPAN_SECONDS)
		{
			return m_PurgedTo;
		}
		RollUp();
		return std::max(m_SummarisedTo, m_PurgedTo);
	}

	std::int64_t HistoryService::LoadMeta(const std::string& key, std::int64_t fallback)
	{
		SqliteStmt stmt(*m_Db, "SELECT value FROM meta WHERE key = ?");
		stmt.Bind(1, key);
		return stmt.Step() ? stmt.ColumnInt64(0) : fallback;
	}

	void HistoryService::StoreMeta(const std::string& key, std::int64_t value)
	{
		SqliteStmt stmt(*m_Db, "INSERT OR REPLACE INTO meta(key, value) VALUES(?, ?)");
		stmt.Bind(1, key);
		stmt.Bind(2, value);
		stmt.Step();
	}

	std::optional<HistoryService::SeriesRow> HistoryService::FindSeriesRow(const std::string& key)
	{
		SqliteStmt stmt(*m_Db, "SELECT id, unit FROM series WHERE key = ?");
		stmt.Bind(1, key);
		if (!stmt.Step())
		{
			return std::nullopt;
		}
		return SeriesRow{ .id = stmt.ColumnInt64(0), .is_state = (STATE_UNIT == stmt.ColumnText(1)) };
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
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("HistoryService::ListSeries", std::source_location::current());

		std::vector<SeriesInfo> result;
		if (!m_Db)
		{
			return result;
		}

		Flush();

		SqliteStmt stmt(*m_Db,
			// A device that did not change for longer than the samples are kept is still
			// listed through its summaries.
			"SELECT s.key, s.unit, s.label, "
			"  MIN(COALESCE(sm.first_ts, h.first_ts), COALESCE(h.first_ts, sm.first_ts)), "
			"  COALESCE(sm.last_ts, h.last_ts), COALESCE(sm.count, 0), "
			"  (SELECT value FROM samples WHERE series_id = s.id ORDER BY ts DESC, rowid DESC LIMIT 1) "
			"FROM series s "
			"LEFT JOIN (SELECT series_id, MIN(ts) AS first_ts, MAX(ts) AS last_ts, COUNT(*) AS count FROM samples GROUP BY series_id) sm ON sm.series_id = s.id "
			"LEFT JOIN (SELECT series_id, MIN(hour) AS first_ts, MAX(hour) + 3600 AS last_ts FROM "
			"  (SELECT series_id, hour FROM hourly_readings UNION ALL SELECT series_id, hour FROM hourly_states) GROUP BY series_id) h ON h.series_id = s.id "
			"WHERE sm.series_id IS NOT NULL OR h.series_id IS NOT NULL ORDER BY s.key");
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
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("HistoryService::QuerySeries", std::source_location::current());

		std::vector<Point> result;
		if (!m_Db || max_points <= 0 || to < from)
		{
			return result;
		}

		Flush();

		const auto series = FindSeriesRow(key);
		if (!series.has_value())
		{
			return result;
		}

		// Bucket width (seconds) so the result has at most ~max_points buckets. Buckets
		// that hold summaries are whole hours, or a summary could belong to two of them.
		const std::int64_t span = (to - from);
		const std::int64_t samples_from = SamplesFrom(from, to);
		std::int64_t bucket = std::max<std::int64_t>(1, span / max_points);
		if (from < samples_from)
		{
			bucket = FloorTo(bucket + HOUR_SECONDS - 1, HOUR_SECONDS);
		}

		// Time-bucket mean: floor each ts to its bucket and average the values.
		SqliteStmt stmt(*m_Db,
			"SELECT bucket, SUM(total) / SUM(n) FROM ("
			"  SELECT (hour / ?1) * ?1 AS bucket, avg * count AS total, count AS n FROM hourly_readings"
			"    WHERE series_id = ?2 AND hour >= ?3 AND hour < ?4 AND hour <= ?6"
			"  UNION ALL"
			"  SELECT (ts / ?1) * ?1, value, 1 FROM samples"
			"    WHERE series_id = ?2 AND ts >= ?5 AND ts <= ?6) "
			"GROUP BY bucket ORDER BY bucket");
		stmt.Bind(1, bucket);
		stmt.Bind(2, series->id);
		stmt.Bind(3, FloorTo(from, HOUR_SECONDS));
		stmt.Bind(4, samples_from);
		stmt.Bind(5, std::max(from, samples_from));
		stmt.Bind(6, to);

		while (stmt.Step())
		{
			result.push_back(Point{ stmt.ColumnInt64(0), stmt.ColumnDouble(1) });
		}
		return result;
	}

	std::optional<HistoryService::Summary> HistoryService::SummariseSeries(const std::string& key, std::int64_t from, std::int64_t to)
	{
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("HistoryService::SummariseSeries", std::source_location::current());

		if (!m_Db)
		{
			return std::nullopt;
		}

		Flush();

		const auto series = FindSeriesRow(key);
		if (!series.has_value())
		{
			return std::nullopt;
		}

		const std::int64_t samples_from = SamplesFrom(from, to);
		SqliteStmt stmt(*m_Db,
			"SELECT COALESCE(SUM(n), 0), MIN(low), MAX(high), SUM(total) / SUM(n) FROM ("
			"  SELECT count AS n, min AS low, max AS high, avg * count AS total FROM hourly_readings"
			"    WHERE series_id = ?1 AND hour >= ?2 AND hour < ?3 AND hour <= ?5"
			"  UNION ALL"
			"  SELECT 1, value, value, value FROM samples"
			"    WHERE series_id = ?1 AND ts >= ?4 AND ts <= ?5)");
		stmt.Bind(1, series->id);
		stmt.Bind(2, FloorTo(from, HOUR_SECONDS));
		stmt.Bind(3, samples_from);
		stmt.Bind(4, std::max(from, samples_from));
		stmt.Bind(5, to);
		if (!stmt.Step() || 0 == stmt.ColumnInt64(0))
		{
			return std::nullopt;
		}
		return Summary{ .min = stmt.ColumnDouble(1), .max = stmt.ColumnDouble(2), .avg = stmt.ColumnDouble(3) };
	}

	HistoryService::StateWindow HistoryService::QueryStates(const std::string& key, std::int64_t from, std::int64_t to, int max_points)
	{
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("HistoryService::QueryStates", std::source_location::current());

		StateWindow window;
		if (!m_Db || max_points <= 0 || to < from)
		{
			return window;
		}

		Flush();

		const auto series = FindSeriesRow(key);
		if (!series.has_value())
		{
			return window;
		}

		// Changes are few, so summaries replace only the samples that were purged.
		const std::int64_t samples_from = std::max(from, std::min(m_PurgedTo, to + 1));

		std::optional<double> before_samples;
		{
			SqliteStmt before(*m_Db, "SELECT value FROM samples WHERE series_id = ? AND ts < ? ORDER BY ts DESC, rowid DESC LIMIT 1");
			before.Bind(1, series->id);
			before.Bind(2, samples_from);
			if (before.Step())
			{
				before_samples = before.ColumnDouble(0);
			}
		}

		if (from < samples_from)
		{
			// A summary does not say when in the hour the device was on. Join the time on to
			// the run of the hour before, or else put it at the end of the hour, where it
			// meets a run in the hour after.
			std::int64_t run_from = 0;
			std::int64_t run_to = -1;
			const auto add_run = [&]
				{
					if (run_to <= from)
					{
						return;
					}
					if (run_from <= from)
					{
						window.initial = 1.0;
					}
					else
					{
						window.transitions.push_back(Point{ run_from, 1.0 });
					}
					if (run_to < samples_from)
					{
						window.transitions.push_back(Point{ run_to, 0.0 });
					}
					window.on_seconds += (std::min(run_to, samples_from) - std::max(run_from, from));
				};

			SqliteStmt stmt(*m_Db, "SELECT hour, on_seconds FROM hourly_states WHERE series_id = ? AND hour >= ? AND hour < ? AND on_seconds > 0 ORDER BY hour");
			stmt.Bind(1, series->id);
			stmt.Bind(2, FloorTo(from, HOUR_SECONDS));
			stmt.Bind(3, samples_from);
			while (stmt.Step())
			{
				const std::int64_t hour = stmt.ColumnInt64(0);
				const std::int64_t on_seconds = stmt.ColumnInt64(1);
				if (hour == run_to)
				{
					run_to = hour + on_seconds;
					continue;
				}
				add_run();
				run_to = hour + HOUR_SECONDS;
				run_from = run_to - on_seconds;
			}
			add_run();

			// Meet the state in which the samples start.
			const bool ends_on = window.transitions.empty() ? window.initial.has_value() : IsOn(window.transitions.back().value);
			if (const bool starts_on = before_samples.has_value() && IsOn(before_samples.value()); starts_on != ends_on)
			{
				window.transitions.push_back(Point{ samples_from, starts_on ? 1.0 : 0.0 });
			}
		}
		else
		{
			window.initial = before_samples;
		}

		// The state can be recorded again without a change (after a restart, for example),
		// so keep only the samples that differ from the one before.
		std::optional<double> current = before_samples;
		std::int64_t current_since = samples_from;
		{
			SqliteStmt stmt(*m_Db, "SELECT ts, value FROM samples WHERE series_id = ? AND ts >= ? AND ts <= ? ORDER BY ts, rowid");
			stmt.Bind(1, series->id);
			stmt.Bind(2, samples_from);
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

	std::int64_t HistoryService::CountHours(const std::string& key, std::int64_t from, std::int64_t to)
	{
		if (!m_Db)
		{
			return 0;
		}

		RollUp();
		const auto series = FindSeriesRow(key);
		if (!series.has_value())
		{
			return 0;
		}

		SqliteStmt stmt(*m_Db, std::format("SELECT COUNT(*) FROM {} WHERE series_id = ? AND hour >= ? AND hour <= ?", series->is_state ? "hourly_states" : "hourly_readings"));
		stmt.Bind(1, series->id);
		stmt.Bind(2, from);
		stmt.Bind(3, to);
		return stmt.Step() ? stmt.ColumnInt64(0) : 0;
	}

	void HistoryService::VisitHours(const std::string& key, std::int64_t from, std::int64_t to, const std::function<void(const HourlySummary&)>& visit)
	{
		if (!m_Db)
		{
			return;
		}

		RollUp();
		const auto series = FindSeriesRow(key);
		if (!series.has_value())
		{
			return;
		}

		SqliteStmt stmt(*m_Db, std::format("SELECT hour, count, {} WHERE series_id = ? AND hour >= ? AND hour <= ? ORDER BY hour",
			series->is_state ? "on_seconds FROM hourly_states" : "min, max, avg FROM hourly_readings"));
		stmt.Bind(1, series->id);
		stmt.Bind(2, from);
		stmt.Bind(3, to);
		while (stmt.Step())
		{
			HourlySummary summary{ .hour = stmt.ColumnInt64(0), .count = stmt.ColumnInt64(1) };
			if (series->is_state)
			{
				summary.on_seconds = stmt.ColumnInt64(2);
			}
			else
			{
				summary.reading = Summary{ .min = stmt.ColumnDouble(2), .max = stmt.ColumnDouble(3), .avg = stmt.ColumnDouble(4) };
			}
			visit(summary);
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
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("HistoryService::RecordAlert", std::source_location::current());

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
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("HistoryService::ListAlerts", std::source_location::current());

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
