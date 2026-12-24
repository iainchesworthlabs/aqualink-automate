#pragma once

#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <vector>

#include <boost/asio/io_context.hpp>
#include <boost/asio/steady_timer.hpp>
#include <boost/signals2.hpp>
#include <nlohmann/json.hpp>
#include <boost/uuid/uuid.hpp>

#include "kernel/auxillary_devices/pump_readings.h"
#include "options/options_history_options.h"

namespace AqualinkAutomate::Kernel
{
	class DataHub;
	class HubLocator;
	class PreferencesHub;
	class StatisticsHub;
	class DataHub_ConfigEvent;
}

namespace AqualinkAutomate::History
{

	class SqliteDb;

	//=========================================================================
	// HistoryService — an embedded SQLite time-series recorder.
	//
	// Subscribes to the DataHub config events and samples temperatures,
	// chemistry (salt/pH/ORP), SWG % and pump speed/power/flow, plus device button-state transitions.
	// Sampling policy: change-driven with a per-series minimum interval to bound
	// the row rate, PLUS a periodic heartbeat so charts have points during steady
	// state.  Numeric series store value rows; state series store transitions
	// only.  Samples buffer in memory and flush in one transaction on a timer so
	// the single-threaded main loop never blocks on fsync (WAL + NORMAL).
	//
	// Disabled (empty --history-db) => the service is simply never constructed
	// and the read API returns 503.
	//=========================================================================
	class HistoryService
	{
	public:
		using ClockFn = std::function<std::int64_t()>;   // unix seconds (UTC)

		HistoryService(boost::asio::io_context& io_context, Kernel::HubLocator& hub_locator, const Options::History::HistorySettings& settings);
		~HistoryService();

		HistoryService(const HistoryService&) = delete;
		HistoryService& operator=(const HistoryService&) = delete;

		// Open the database, create the schema, subscribe to hub events and start
		// the flush / heartbeat / retention timers. Throws on a fatal DB error.
		void Start();
		void Stop();

		struct SeriesInfo
		{
			std::string key;
			std::string unit;
			std::string label;   // friendly display name (device and pump series); empty for the others
			std::int64_t first_ts{ 0 };
			std::int64_t last_ts{ 0 };
			std::int64_t count{ 0 };
			double last_value{ 0.0 };
		};

		struct Point
		{
			std::int64_t ts{ 0 };
			double value{ 0.0 };
		};

		// Exact figures over a window. The points of a long window are bucket averages,
		// which hide the extremes.
		struct Summary
		{
			double min{ 0.0 };
			double max{ 0.0 };
			double avg{ 0.0 };
		};

		// What a state (on/off) series did in a window.
		struct StateWindow
		{
			std::optional<double> initial;     // state at the start; unset when nothing was recorded before it
			std::vector<Point> transitions;    // changes only, in time order
			std::int64_t on_seconds{ 0 };      // exact, even when transitions were merged
		};

		enum class AlertState
		{
			Raised,    // still raised
			Cleared,
			Unknown    // the application stopped while it was raised, so its end was not seen
		};

		struct AlertEvent
		{
			std::string condition;
			AlertState state{ AlertState::Raised };
			std::int64_t raised_ts{ 0 };
			std::optional<std::int64_t> cleared_ts;
			std::string detail;                                   // ENGLISH text given when it was raised
			nlohmann::json params = nlohmann::json::object();
		};

		// Record an alert transition. One row holds the whole life of an alert: a clear
		// closes the row, and a repeated raise of an open alert (its details changed)
		// updates it. After a restart the conditions are evaluated again, so an alert
		// raised within ALERT_RESUME_SECONDS of Start() that was open at shutdown
		// continues its row instead of starting a new one.
		void RecordAlert(const std::string& condition, bool raised, std::int64_t ts, const std::string& detail, const nlohmann::json& params);

		// Alerts raised before `before` (unix seconds), newest first.
		std::vector<AlertEvent> ListAlerts(std::int64_t before, int limit);

		// Read API (used by WebRoute_History). Each flushes pending samples first.
		std::vector<SeriesInfo> ListSeries();
		bool SeriesExists(const std::string& key);
		// Bucket-averaged downsample of [from, to] into at most max_points buckets.
		std::vector<Point> QuerySeries(const std::string& key, std::int64_t from, std::int64_t to, int max_points);
		//
		// The three queries below read hourly summaries for the part of the window whose
		// samples were purged, and for the whole of a window longer than
		// SUMMARY_SPAN_SECONDS, which is then resolved to one hour at best.
		//
		// Unset when the window has no samples.
		std::optional<Summary> SummariseSeries(const std::string& key, std::int64_t from, std::int64_t to);
		// The state changes in [from, to]. Averaging on/off samples gives neither state, so
		// when there are more than max_points changes, pauses too short to see at that
		// resolution are joined into the run around them.
		StateWindow QueryStates(const std::string& key, std::int64_t from, std::int64_t to, int max_points);
		// Unset for an unknown key.
		std::optional<SeriesInfo> FindSeries(const std::string& key);

		// Stored samples in [from, to], not downsampled, for the CSV export.
		std::int64_t CountSamples(const std::string& key, std::int64_t from, std::int64_t to);
		void VisitSamples(const std::string& key, std::int64_t from, std::int64_t to, const std::function<void(const Point&)>& visit);

		// One hour of a series. A reading has min, max and avg; a state series has on_seconds.
		struct HourlySummary
		{
			std::int64_t hour{ 0 };        // start of the hour, unix seconds
			std::int64_t count{ 0 };       // samples, or changes of state
			std::optional<Summary> reading;
			std::optional<std::int64_t> on_seconds;
		};

		// The hourly summaries of the complete hours that start in [from, to], for the CSV
		// export. An hour without samples, or in which a device stayed off, has none.
		std::int64_t CountHours(const std::string& key, std::int64_t from, std::int64_t to);
		void VisitHours(const std::string& key, std::int64_t from, std::int64_t to, const std::function<void(const HourlySummary&)>& visit);

		// Unit of the series that record on/off states rather than readings.
		static constexpr std::string_view STATE_UNIT = "state";

		// Exposed for tests / timers.
		void Flush();
		void PurgeOld();
		// Summarise the hours completed since the last call. Purging and the queries that
		// read summaries call it, so it needs no timer.
		void RollUp();
		void Heartbeat();

		// Record a numeric sample (throttled unless is_heartbeat). Public for tests.
		void RecordNumeric(const std::string& key, const std::string& unit, double value, bool is_heartbeat = false, const std::string& label = {});
		// Record a device-state transition (never throttled, no heartbeat).
		void RecordState(const std::string& key, double value);
		// Record a device-state transition keyed by the button's stable identity,
		// carrying the (mutable) friendly label as series metadata. The canonical
		// key is the button UUID so a device that gets relabelled mid-session
		// (e.g. "Aux5" -> "Pool Light") never produces two series. Public for tests.
		void RecordDeviceState(const std::string& key, const std::string& label, double value);

		void SetClock(ClockFn clock) { m_Clock = std::move(clock); }

	private:
		void OnConfigEvent(const std::shared_ptr<Kernel::DataHub_ConfigEvent>& event);
		void SampleCurrentState(bool is_heartbeat);
		// Record the speed, power and flow a pump reported, one series each.
		void RecordPumpReadings(const boost::uuids::uuid& device_id, const std::string& label, const std::optional<Kernel::PumpReadings>& readings, bool is_heartbeat = false);
		std::int64_t EnsureSeries(const std::string& key, const std::string& unit, const std::string& label = {});
		// Add the `label` column to pre-existing databases (idempotent).
		void MigrateSchema();
		// Fold a legacy label-keyed device series into the UUID-keyed series, then
		// drop the legacy row. No-op when the legacy series does not exist.
		void MergeLegacyDeviceSeries(const std::string& legacy_key, std::int64_t target_id);
		void LoadInterruptedAlerts();

		struct SeriesRow
		{
			std::int64_t id{ 0 };
			bool is_state{ false };
		};
		std::optional<SeriesRow> FindSeriesRow(const std::string& key);
		void RollUpStates(std::int64_t series_id, std::int64_t from, std::int64_t to);
		// The time from which a query over [from, to] reads samples; before it, summaries.
		std::int64_t SamplesFrom(std::int64_t from, std::int64_t to);
		std::int64_t LoadMeta(const std::string& key, std::int64_t fallback);
		void StoreMeta(const std::string& key, std::int64_t value);
		void ScheduleFlush();
		void ScheduleHeartbeat();
		void SchedulePurge();

	private:
		Options::History::HistorySettings m_Settings;
		std::shared_ptr<Kernel::DataHub> m_DataHub;
		std::shared_ptr<Kernel::PreferencesHub> m_PreferencesHub;
		std::shared_ptr<Kernel::StatisticsHub> m_StatisticsHub;

		// Total decoded messages at the previous heartbeat; unset before the first one.
		std::optional<std::uint64_t> m_LastHeartbeatMessageCount;

		std::unique_ptr<SqliteDb> m_Db;
		ClockFn m_Clock;
		bool m_Running{ false };

		// key -> series row id (cache so we insert each series once).
		std::map<std::string, std::int64_t, std::less<>> m_SeriesIds;

		// key -> last persisted label, so a relabel updates the row only on change.
		std::map<std::string, std::string, std::less<>> m_SeriesLabels;

		// Legacy device-series keys whose merge has already been attempted, so the
		// one-time fold runs at most once per (legacy-key) per process.
		std::set<std::string, std::less<>> m_DeviceMergeChecked;

		// Throttle bookkeeping: key -> last buffered sample timestamp.
		std::map<std::string, std::int64_t, std::less<>> m_LastSampleTs;

		struct Buffered { std::int64_t series_id; std::int64_t ts; double value; };
		std::vector<Buffered> m_Buffer;

		// condition -> alert_events row that is open in this process.
		std::map<std::string, std::int64_t, std::less<>> m_OpenAlerts;

		// condition -> alert_events row that was still open when the previous process ended.
		std::map<std::string, std::int64_t, std::less<>> m_InterruptedAlerts;
		std::int64_t m_StartTs{ 0 };

		// Hours before this time have summaries.
		std::int64_t m_SummarisedTo{ 0 };
		// Samples before this time were purged.
		std::int64_t m_PurgedTo{ 0 };

		boost::asio::steady_timer m_FlushTimer;
		boost::asio::steady_timer m_HeartbeatTimer;
		boost::asio::steady_timer m_PurgeTimer;

		boost::signals2::scoped_connection m_ConfigConn;

		// Minimum seconds between change-driven samples of the same series.
		static constexpr std::int64_t MIN_SAMPLE_INTERVAL_SECONDS = 60;
		// Heartbeat cadence.
		static constexpr int HEARTBEAT_SECONDS = 300;

	public:
		static constexpr std::int64_t HOUR_SECONDS = 3600;
		// Queries over more than 30 days (and an hour) read hourly summaries.
		static constexpr std::int64_t SUMMARY_SPAN_SECONDS = (30 * 86400) + HOUR_SECONDS;
		// Long enough for the slowest condition (a silent device) to be raised again.
		static constexpr std::int64_t ALERT_RESUME_SECONDS = 900;
	};

}
// namespace AqualinkAutomate::History
