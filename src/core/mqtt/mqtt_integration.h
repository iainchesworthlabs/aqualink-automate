#pragma once

#include <chrono>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_set>

#include <boost/asio/io_context.hpp>
#include <nlohmann/json.hpp>

#include <boost/signals2.hpp>

#include "interfaces/icommanddispatcher.h"
#include "kernel/command_tracker.h"
#include "kernel/data_hub.h"
#include "kernel/equipment_hub.h"
#include "kernel/hub_locator.h"
#include "kernel/energy_hub.h"
#include "kernel/preferences_hub.h"
#include "kernel/statistics_hub.h"
#include "mqtt/ha_discovery.h"
#include "mqtt/mqtt_hub.h"
#include "options/options_mqtt_options.h"
#include "utility/callback_timer.h"

namespace AqualinkAutomate::Mqtt
{

	/// High-level MQTT integration class that orchestrates MQTT functionality.
	/// Provides a simple interface for the main application to enable MQTT
	/// data publishing and command handling.
	class MqttIntegration
	{
	public:
		explicit MqttIntegration(boost::asio::io_context& io_context, const Options::Mqtt::MqttSettings& settings);
		~MqttIntegration() = default;

		// Non-copyable, non-movable
		MqttIntegration(const MqttIntegration&) = delete;
		MqttIntegration& operator=(const MqttIntegration&) = delete;
		MqttIntegration(MqttIntegration&&) = delete;
		MqttIntegration& operator=(MqttIntegration&&) = delete;

		//---------------------------------------------------------------------
		// LIFECYCLE
		//---------------------------------------------------------------------

		/// Start the MQTT integration. Only starts if enabled in settings.
		void Start();

		/// Stop the MQTT integration.
		void Stop();

		/// Publish the deferred discovery config if the seed grace window has elapsed.  A
		/// timer calls this; a test can call it instead of waiting.
		void PublishDiscoveryIfSeedExpired();

		/// Test seam: override the monotonic clock backing the HA-discovery seed-grace
		/// deadline so that it can be driven deterministically without
		/// a real wait. Defaults to std::chrono::steady_clock::now.
		using SteadyClockFn = std::function<std::chrono::steady_clock::time_point()>;
		void SetSteadyClock(SteadyClockFn clock) { m_SteadyNow = std::move(clock); }

		/// Supply the check for "is the pool controller sending data?". A timer calls it
		/// every second and publishes changes to the Home Assistant panel availability topic. Until it is set,
		/// the panel is reported as connected.
		using PanelConnectedFn = std::function<bool()>;
		void SetPanelConnectedCheck(PanelConnectedFn check) { m_PanelConnected = std::move(check); }

		/// Publish the panel availability if it differs from the last published value.  A timer
		/// calls this; a test can call it instead of waiting.
		void PublishPanelAvailabilityIfChanged();

		/// Check if MQTT is enabled in settings.
		bool IsEnabled() const;

		/// Check if MQTT is currently running and connected.
		bool IsRunning() const;

		//---------------------------------------------------------------------
		// HUB CONNECTIONS
		//---------------------------------------------------------------------

		/// Connect to all hubs using the hub locator.
		void ConnectHubs(Kernel::HubLocator& hub_locator);

		/// Connect to individual hubs. Any of them may be nullptr, with that part degraded:
		/// without the dispatcher every inbound command is rejected, and without the preferences
		/// hub the HA setpoint number entities stay Celsius. Neither has a default, so a caller
		/// cannot leave them out by accident.
		void ConnectHubs(
			const std::shared_ptr<Kernel::DataHub>& data_hub,
			const std::shared_ptr<Kernel::EquipmentHub>& equipment_hub,
			const std::shared_ptr<Kernel::StatisticsHub>& statistics_hub,
			const std::shared_ptr<Kernel::PreferencesHub>& preferences_hub,
			const std::shared_ptr<Interfaces::ICommandDispatcher>& command_dispatcher);

		/// Connect to the energy hub (optional): publishes the energy topic and, when
		/// Home Assistant discovery is on, the energy sensors.
		void ConnectEnergyHub(const std::shared_ptr<Kernel::EnergyHub>& energy_hub);

		/// Publish what became of each accepted command on response/outcome, and add its
		/// command_id to the command responses. Call it before Start().
		void ConnectCommandTracker(const std::shared_ptr<Kernel::CommandTracker>& command_tracker);

		//---------------------------------------------------------------------
		// ACCESS
		//---------------------------------------------------------------------

		/// Get the underlying MQTT hub for advanced use cases.
		std::shared_ptr<MqttHub> GetMqttHub() const;

	private:
		//---------------------------------------------------------------------
		// DEFAULT COMMAND HANDLERS
		//---------------------------------------------------------------------

		void RegisterDefaultCommands();
		void RegisterDeviceCommand();
		void RegisterSetpointCommand();
		void RegisterDynamicDeviceCommands();

		/// Warn once for each other Aqualink Automate device that has a discovery config on the
		/// broker. It is usually left over from an earlier installation, whose entities make
		/// Home Assistant add "_2" to the entity IDs of this one.
		void WarnAboutOtherDevice(std::string_view topic, const std::string& payload);

		/// Publish the panel availability when it differs from the last published value.

	private:
		const Options::Mqtt::MqttSettings m_Settings;
		std::shared_ptr<MqttHub> m_Hub;

		// Home Assistant discovery
		std::shared_ptr<HomeAssistantDiscovery> m_HaDiscovery;
		boost::signals2::scoped_connection m_HaConnectedConnection;
		boost::signals2::scoped_connection m_HaDevicesConnection;

		// HA discovery-config seed: on connect we read back the broker's existing retained
		// discovery config BEFORE publishing a new one, so entities for devices that no longer
		// exist can be tombstoned (removed from HA). The first discovery publish is deferred until
		// that config arrives or the grace window elapses (a fresh broker has none).
		boost::signals2::scoped_connection m_HaConfigSeedConnection;
		bool m_HaSeedPending{ false };
		std::chrono::steady_clock::time_point m_HaSeedDeadline;
		std::string m_HaConfigTopic;
		std::unordered_set<std::string> m_OtherDevicesReported;
		static constexpr std::chrono::seconds HA_SEED_GRACE{ 3 };
		Utility::CallbackTimer m_HaSeedTimer;

		// Monotonic clock for the HA seed-grace deadline; overridable in tests via
		// SetSteadyClock(). Production uses the real steady_clock.
		SteadyClockFn m_SteadyNow{ [] { return std::chrono::steady_clock::now(); } };

		// Panel availability: the check supplied by the application, and the value last published
		// on this broker connection (empty until the first publish after a connect).
		PanelConnectedFn m_PanelConnected;
		std::optional<bool> m_PublishedPanelConnected;
		static constexpr std::chrono::seconds PANEL_CHECK_INTERVAL{ 1 };
		Utility::CallbackTimer m_PanelCheckTimer;

		// Weak references to connected hubs
		std::weak_ptr<Kernel::DataHub> m_DataHub;
		std::weak_ptr<Kernel::EquipmentHub> m_EquipmentHub;
		std::weak_ptr<Kernel::StatisticsHub> m_StatisticsHub;
		std::weak_ptr<Kernel::PreferencesHub> m_PreferencesHub;
		std::weak_ptr<Interfaces::ICommandDispatcher> m_CommandDispatcher;
		std::weak_ptr<Kernel::CommandTracker> m_CommandTracker;
		boost::signals2::scoped_connection m_CommandFinishedConnection;

		// Republishes the HA discovery configs when Temperature_DisplayUnits
		// changes (the setpoint number entities' unit/range follow it).
		boost::signals2::scoped_connection m_PrefsUnitsConnection;

		// Republishes them when energy tracking is turned on or off, or its currency changes.
		boost::signals2::scoped_connection m_EnergyConnection;
	};

	/// Factory function to create MqttIntegration from settings.
	/// Returns nullptr if MQTT is not enabled.
	std::shared_ptr<MqttIntegration> CreateMqttIntegration(boost::asio::io_context& io_context, const Options::Mqtt::MqttSettings& settings);

}
// namespace AqualinkAutomate::Mqtt
