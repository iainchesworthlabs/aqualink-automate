#pragma once

#include <memory>
#include <string>
#include <utility>
#include <vector>

#include <boost/signals2.hpp>
#include <nlohmann/json.hpp>

#include "interfaces/icommanddispatcher.h"
#include "kernel/data_hub.h"
#include "kernel/energy_hub.h"
#include "kernel/preferences_hub.h"
#include "mqtt/mqtt_client.h"
#include "mqtt/mqtt_device_identity.h"
#include "mqtt/mqtt_topic_scheme.h"
#include "options/options_mqtt_options.h"
#include "utility/transparent_string_hash.h"


namespace AqualinkAutomate::Mqtt
{

	/// Publishes Home Assistant MQTT Discovery configuration payloads so that
	/// HA auto-discovers sensors and binary_sensors for the pool controller.
	///
	/// Fixed sensors point HA at granular topics:
	///   {prefix}/pool/temperatures, {prefix}/pool/chemistry,
	///   {prefix}/pool/circulation, {prefix}/system/status.
	/// Dynamic devices (pumps, heaters, etc.) get per-device short-string state topics
	/// at {prefix}/ha/{category}_{slug}; richer entities that need decoded fields (the
	/// chlorinator's generating %, boost, health) read the JSON status blob at
	/// {prefix}/device/{slug}. All these topics are constructed via the shared
	/// Mqtt::TopicScheme so a component's state_topic always matches the publisher.
	class HomeAssistantDiscovery
	{
	public:
		/// The origin name in the discovery payload. It identifies the configs of this application.
		static constexpr const char* ORIGIN_NAME{ "aqualink-automate" };

		/// The device name. Home Assistant derives the entity IDs from it.
		static constexpr const char* DEVICE_NAME{ "aqualink-automate" };

		HomeAssistantDiscovery(std::shared_ptr<MqttClient> client, const Options::Mqtt::MqttSettings& settings);

		/// Store a weak reference to the data hub for reading device info.
		void ConnectDataHub(const std::shared_ptr<Kernel::DataHub>& data_hub);

		/// Store a weak reference to the preferences hub. Drives the setpoint
		/// NUMBER entities' unit (see AddSetpointComponents): unlike sensors,
		/// HA does not convert number entities to its own unit system, so they
		/// follow the user's Temperature_DisplayUnits preference instead.
		void ConnectPreferencesHub(const std::shared_ptr<Kernel::PreferencesHub>& preferences_hub);

		/// Connect the command dispatcher. A light gets an entity that sets its level or colour only
		/// while there is a controller for such commands.
		void ConnectCommandDispatcher(const std::shared_ptr<Interfaces::ICommandDispatcher>& command_dispatcher);

		/// Connect to the energy hub. The energy sensors exist only while it is enabled.
		void ConnectEnergyHub(const std::shared_ptr<Kernel::EnergyHub>& energy_hub);

		/// Publish all discovery configs (fixed sensors + dynamic devices). Sends nothing when the
		/// payload is the same as the last one published; see ForgetPublishedConfig().
		void PublishDiscoveryConfigs();

		/// Publish "online" (retained) to the availability topic.
		void PublishOnline() const;

		/// Make the next PublishDiscoveryConfigs() publish even if nothing changed. Call on every
		/// broker connect: the broker may have lost its retained messages.
		void ForgetPublishedConfig();

		/// Publish (retained) whether the application is receiving data from the pool controller.
		void PublishPanelAvailability(bool connected);

		/// Publish current state for each dynamic device to per-device topics.
		void PublishDeviceStates();

		/// Seed the published-component set from an EXISTING retained discovery config (read back
		/// from the broker at startup). Any component it lists that the next PublishDiscoveryConfigs
		/// no longer emits is then tombstoned, so entity ghosts left by a prior run are removed from
		/// Home Assistant. Safe to call before the first publish; ignores malformed payloads.
		void AdoptRetainedComponents(const std::string& retained_config_payload);

		//---------------------------------------------------------------------
		// HELPERS (public for testability)
		//---------------------------------------------------------------------

		/// Build the shared HA "device" object for all entities.
		nlohmann::json BuildDeviceObject() const;

		/// Build the "origin" object.
		nlohmann::json BuildOriginObject() const;

		/// Build the default availability array: an entity is available only while the application
		/// is connected to the broker AND the pool controller is sending data.
		nlohmann::json BuildAvailability() const;

		/// Build the availability array for entities about the application itself (start time and
		/// alerts), which must stay available while the pool controller is silent.
		nlohmann::json BuildAppAvailability() const;

		/// Convert a label like "Filter Pump" to "filter_pump".
		static std::string Slugify(const std::string& input);

		/// Build a unique ID: "aqualink_{prefix}_{suffix}".
		std::string UniqueId(const std::string& suffix) const;

		/// Get the availability topic.
		std::string AvailabilityTopic() const;

		/// Get the topic that says whether the pool controller is sending data.
		std::string PanelAvailabilityTopic() const;

		/// Get the pool temperatures topic.
		std::string TemperaturesTopic() const;

		/// Get the pool chemistry topic.
		std::string ChemistryTopic() const;

		/// Get the energy topic.
		std::string EnergyTopic() const;

		/// Get the pool circulation topic.
		std::string CirculationTopic() const;

		/// Get the pool configuration topic (pool type, system board, operating mode, date/time).
		std::string ConfigurationTopic() const;

		/// Get the system status topic.
		std::string SystemStatusTopic() const;

		/// Get the consolidated alert-state topic that the alert binary_sensors read
		/// and that the AlertMonitor's MQTT sink publishes to.
		std::string AlertStateTopic() const;

	private:
		//---------------------------------------------------------------------
		// COMPONENT BUILDERS (populate cmps JSON object)
		//---------------------------------------------------------------------

		void AddTemperatureSensorComponents(nlohmann::json& cmps) const;
		void AddSetpointComponents(nlohmann::json& cmps) const;
		void AddChemistrySensorComponents(nlohmann::json& cmps) const;
		void AddEnergySensorComponents(nlohmann::json& cmps);
		void AddCirculationComponents(nlohmann::json& cmps) const;
		void AddSystemComponents(nlohmann::json& cmps) const;

		/// Add one `binary_sensor` (device_class: problem) per AlertMonitor
		/// condition, all reading the consolidated AlertStateTopic().
		void AddAlertComponents(nlohmann::json& cmps) const;

		void AddDynamicDeviceComponents(nlohmann::json& cmps);

		/// Add one `climate` entity per body of water that has its own heater, combining the
		/// heater status and enable command with the body's temperature and setpoint.
		void AddClimateComponents(nlohmann::json& cmps);

		/// Move the pool, spa and chlorinator components out of `cmps` and return them as the
		/// `cdevs` list (child devices). Every other component stays on the main device.
		nlohmann::json ExtractChildDevices(nlohmann::json& cmps) const;

		/// How a writable temperature entity is declared, from the display unit preference.
		struct SetpointUnits
		{
			const char* field;   // "celsius" / "fahrenheit": the payload field that is read
			const char* symbol;  // unit_of_measurement of a number entity
			const char* letter;  // temperature_unit of a climate entity
			double min;
			double max;
			double step;
		};
		SetpointUnits ResolveSetpointUnits() const;

		/// Add one writable `switch` entity for a labelled device (pump/chlorinator/auxiliary),
		/// mapping its live state string to state_on/state_off.
		void AddDeviceSwitch(nlohmann::json& cmps, TopicScheme::DeviceCategory category,
			const DeviceIdentity& identity,
			const std::string& state_on, const std::string& state_off) const;

		/// Add a variable-speed pump's speed, power and flow sensors, which read the device's
		/// JSON status blob. Adds nothing for any other pump.
		void AddPumpReadingComponents(nlohmann::json& cmps, const std::shared_ptr<Kernel::AuxillaryDevice>& dev) const;

		/// Add the running and faults entities for a heater whose unit reports on the bus. Adds
		/// nothing for a heater known only from the panel.
		void AddHeaterReportComponents(nlohmann::json& cmps, const std::shared_ptr<Kernel::AuxillaryDevice>& dev) const;

		// The brightness and the pattern of a light that has them, and a `light` entity that sets them
		// if a command exists.
		void AddLightDescriptionComponents(nlohmann::json& cmps, const std::string& key, const std::string& slug, const std::shared_ptr<Kernel::AuxillaryDevice>& dev) const;

		/// Add the chlorinator's extra entities (generating %, boost, health, setpoint,
		/// boost switch) that read the device's JSON status blob.
		void AddChlorinatorComponents(nlohmann::json& cmps, const std::shared_ptr<Kernel::AuxillaryDevice>& dev) const;

		std::string SetpointCommandTopic(const std::string& target) const;
		std::string DeviceCommandTopic(const std::string& slug) const;
		std::string DeviceStateTopic(const std::string& slug) const;
		std::string ChlorinatorCommandTopic(const std::string& command) const;
		std::string CirculationCommandTopic() const;
		std::string HeaterCommandTopic(const std::string& slug) const;
		std::string LightCommandTopic(const std::string& slug) const;

		/// Resolve which bodies are installed, for config-respecting entity gating. Returns
		/// {has_pool, has_spa}. Until bodies are known (config not yet detected) BOTH are true so
		/// no entity is missing during discovery; once bodies exist they are respected exactly
		/// (pool-only -> {true,false}, spa-only -> {false,true}, combo/dual -> {true,true}).
		std::pair<bool, bool> ResolveBodyPresence() const;

	private:
		std::shared_ptr<MqttClient> m_Client;
		Options::Mqtt::MqttSettings m_Settings;
		std::weak_ptr<Kernel::DataHub> m_DataHub;
		std::weak_ptr<Kernel::PreferencesHub> m_PreferencesHub;
		std::weak_ptr<Kernel::EnergyHub> m_EnergyHub;
		std::weak_ptr<Interfaces::ICommandDispatcher> m_CommandDispatcher;

		// Discovery component keys published last cycle (key -> platform "p"). A component that
		// disappears - a removed/relabelled device, or a config-gated entity (e.g. the Spa sensor
		// on a pool-only system) - is tombstoned in the next bundled config (an empty component
		// {"p": platform}) so Home Assistant drops the entity. See PublishDiscoveryConfigs().
		Utility::StringMap<std::string> m_PublishedComponentKeys;

		// The discovery payload last published, so an unchanged one is not sent again.
		std::string m_PublishedConfig;

		// HA per-device state topics published last cycle; cleared with an empty retained payload
		// when a device drops out so its state topic does not linger. See PublishDeviceStates().
		Utility::StringSet m_PublishedStateTopics;
	};

}
// namespace AqualinkAutomate::Mqtt
