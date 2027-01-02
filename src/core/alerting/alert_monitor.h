#pragma once

#include <chrono>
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

#include "alerting/alert_condition.h"
#include "kernel/auxillary_devices/heater_report.h"
#include "options/options_alerting_options.h"

namespace AqualinkAutomate::Kernel
{
	class DataHub;
	class EquipmentHub;
	class StatisticsHub;
	class PreferencesHub;
	class HubLocator;
}
// namespace AqualinkAutomate::Kernel

namespace AqualinkAutomate::Alerting
{

	//=========================================================================
	// AlertMonitor — a plain io_context service (not a hub) that watches for
	// fault conditions and emits raised/cleared transitions to a set of sinks.
	//
	// Conditions are LATCHED: a transition fires only on an edge (cleared->raised
	// or raised->cleared), never on repeats.  The exceptions are device_lost_comms
	// and heater_fault, which are raised again when the list of devices or faults
	// changes.  Evaluation is re-derived from live hub state, so the monitor is stateless across restarts — conditions simply
	// re-evaluate from whatever the hubs currently report.
	//
	// Sinks (MQTT problem entities, optional webhook, the WebSocket/UI channel)
	// are registered as callbacks so the engine stays decoupled and unit-testable
	// in isolation.  The clock is injectable for deterministic tests.
	//=========================================================================
	class AlertMonitor
	{
	public:
		using Sink = std::function<void(const AlertTransition&)>;
		using ClockFn = std::function<std::int64_t()>;   // returns unix seconds (UTC)

		AlertMonitor(boost::asio::io_context& io_context, Kernel::HubLocator& hub_locator, const Options::Alerting::AlertingSettings& settings);
		~AlertMonitor();

		AlertMonitor(const AlertMonitor&) = delete;
		AlertMonitor& operator=(const AlertMonitor&) = delete;

		// Register a sink invoked once per condition transition.
		void AddSink(Sink sink);

		// Register a sink invoked while an alert stays raised, once every
		// PreferencesHub::AlertWebhookRepeatHours (0 = never).  It gets the raised
		// transition again with `reminder` set.
		void AddReminderSink(Sink sink);

		// Subscribe to hub signals and start the comms-timeout timer.
		void Start();

		// Disconnect signals and cancel the timer.
		void Stop();

		// Re-evaluate every condition against current hub state.  Called on hub
		// events and on each comms-timer tick; also a deterministic test seam.
		void EvaluateAll();

		// Individual evaluators (exposed for targeted unit tests).
		void EvaluateSaltLow();
		void EvaluateChlorinatorWarning();
		void EvaluateChlorinatorFault();
		void EvaluateHeaterFault();
		void EvaluateSpaNotWarming();
		void EvaluateServiceMode();
		void EvaluateTimeoutMode();
		void EvaluateSerialCommsLoss();
		void EvaluateTemperatureStale();
		void EvaluateDeviceLostComms();
		void EvaluateRepliesPaused();
		void EvaluatePanelClock();
		void EvaluateIAqualinkStuck();
		void EvaluateReminders();

		// Inject a deterministic clock (unix seconds).  Must be called before
		// Start() in tests that assert timing-dependent behaviour.
		void SetClock(ClockFn clock) { m_Clock = std::move(clock); }

		// Current latched state of a condition (false if unknown).
		bool IsRaised(std::string_view condition) const;

		// True while the pool controller is sending data: at least one message has been
		// decoded since the start, and serial_comms_loss is not raised.
		bool IsPanelConnected();

		// Consolidated state document: { "<condition>": "true"|"false", ... } for
		// every catalogue condition.  This is what the HA binary_sensors read.
		nlohmann::json BuildStateJson() const;

	public:
		// A device must stay silent for this long, after its own watchdog has expired,
		// before device_lost_comms names it.
		static constexpr std::int64_t DEVICE_COMMS_GRACE_SECONDS{ 300 };

		// A heater must report a fault for this long before heater_fault is raised, so that a switch
		// that changes for a moment when the water starts to flow causes no alert.
		static constexpr std::int64_t HEATER_FAULT_DELAY_SECONDS{ 30 };

		// spa_not_warming is raised when the spa heater runs for this long and the water does not become
		// warmer by the rise. Panels report whole degrees, so a smaller rise cannot be seen.
		static constexpr std::int64_t SPA_WARMING_SECONDS{ 1800 };
		static constexpr double SPA_WARMING_RISE_CELSIUS{ 0.5 };

		// A heater stops a little below its set point, so a spa this near to it is warm enough.
		static constexpr double SPA_READY_MARGIN_CELSIUS{ 1.0 };

		// With no message at all for this long the whole bus is quiet, so the silence
		// of one device says nothing about that device.
		static constexpr std::int64_t BUS_QUIET_SECONDS{ 30 };

		// temperature_stale is raised after this time. In recordings, the first reading arrived at most
		// 17 seconds after the pump started.
		static constexpr std::int64_t TEMPERATURE_STALE_DELAY_SECONDS{ 120 };

		// panel_clock_wrong is raised at the first difference and cleared at the second one, so
		// that a clock near the limit does not raise and clear it again and again.
		static constexpr std::chrono::minutes PANEL_CLOCK_RAISE_DIFFERENCE{ 5 };
		static constexpr std::chrono::minutes PANEL_CLOCK_CLEAR_DIFFERENCE{ 3 };

		// The difference must continue for this long. At a daylight saving change, the panel can
		// change its clock some minutes before or after the local time changes.
		static constexpr std::int64_t PANEL_CLOCK_GRACE_SECONDS{ 600 };

		// The panel sends its time each minute, so an older reading tells nothing about now.
		static constexpr std::int64_t PANEL_CLOCK_MAX_AGE_SECONDS{ 1800 };

		// iaqualink_stuck is raised after this time. It is longer than
		// DataHub::IAQUALINK_SERVICE_PAGE_PERIOD, so a usual end of service mode does not raise it.
		static constexpr std::int64_t IAQUALINK_STUCK_DELAY_SECONDS{ 180 };

	private:
		struct RaisedAlert
		{
			AlertTransition transition;
			std::int64_t last_sent{ 0 };
		};

		struct SilentDevice
		{
			std::string kind;              // CommsDeviceKindKey()
			std::string name;              // ENGLISH name for the detail text
			std::string id;                // bus address, e.g. "0x50"
			std::int64_t silent_since{ 0 };
			bool alerted{ false };
		};

		struct FaultyHeater
		{
			bool is_heat_pump{ false };
			std::set<Kernel::HeaterFaults> faults;
			std::int64_t faulty_since{ 0 };
			bool alerted{ false };
		};

		// The temperature from which the spa must become warmer, and the time at which the wait started.
		struct SpaWarming
		{
			double celsius{ 0.0 };
			std::int64_t since{ 0 };
		};

		bool IsSpaHeating() const;
		bool IsFilterPumpRunning() const;
		bool IsWholeBusQuiet() const;

		void EmitTransition(std::string_view key, bool raised, std::string detail, nlohmann::json params);
		void SetCondition(std::string_view key, bool raised, std::string detail, nlohmann::json params = nlohmann::json::object());
		// Raise a condition, or publish it again if it is raised already.
		void SetOrRepeatCondition(std::string_view key, std::string detail, nlohmann::json params);
		void ScheduleCommsTimer();

	private:
		Options::Alerting::AlertingSettings m_Settings;

		std::shared_ptr<Kernel::DataHub> m_DataHub;
		std::shared_ptr<Kernel::EquipmentHub> m_EquipmentHub;
		std::shared_ptr<Kernel::StatisticsHub> m_StatisticsHub;
		std::shared_ptr<Kernel::PreferencesHub> m_PreferencesHub;

		// condition key -> raised?  Transparent comparator allows string_view lookup.
		std::map<std::string, bool, std::less<>> m_Latched;

		// The alerts that are raised now, for the reminders.
		std::map<std::string, RaisedAlert, std::less<>> m_RaisedAlerts;

		std::vector<Sink> m_Sinks;
		std::vector<Sink> m_ReminderSinks;
		ClockFn m_Clock;

		boost::asio::steady_timer m_CommsTimer;
		bool m_Running{ false };

		// serial_comms_loss tracking: the last observed total message count and the
		// wall-clock second at which it last changed.
		std::uint64_t m_LastMessageCount{ 0 };
		std::int64_t m_LastMessageChangeTs{ 0 };
		bool m_HaveCommsBaseline{ false };
		bool m_HaveSeenTraffic{ false };

		// device_lost_comms tracking: the devices that are silent now, keyed by
		// "<kind>@<bus id>" so that the alert lists them in a stable order.
		std::map<std::string, SilentDevice, std::less<>> m_SilentDevices;

		// heater_fault tracking: the heaters that reported a fault last, by bus id.
		std::map<std::string, FaultyHeater, std::less<>> m_FaultyHeaters;

		// spa_not_warming tracking; empty while the spa does not heat.
		std::optional<SpaWarming> m_SpaWarming;

		// panel_clock_wrong tracking: when the difference became too large.
		std::optional<std::int64_t> m_PanelClockWrongSince;

		// iaqualink_stuck tracking: since when the panel shows the service page without service mode.
		std::optional<std::int64_t> m_IAqualinkStuckSince;

		// temperature_stale tracking: since when the pump runs with an old reading.
		std::optional<std::int64_t> m_TemperatureStaleSince;

		boost::signals2::scoped_connection m_DataHubConn;
		boost::signals2::scoped_connection m_SystemStateConn;
		boost::signals2::scoped_connection m_EquipmentConn;
	};

}
// namespace AqualinkAutomate::Alerting
