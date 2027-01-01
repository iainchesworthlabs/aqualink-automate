#include <algorithm>
#include <array>
#include <format>
#include <memory>
#include <optional>
#include <source_location>
#include <string>
#include <tuple>
#include <vector>

#include <magic_enum/magic_enum.hpp>

#include "alerting/alert_condition.h"
#include "kernel/auxillary_devices/pump_readings.h"
#include "kernel/auxillary_traits/auxillary_traits_helpers.h"
#include "kernel/auxillary_traits/auxillary_traits_types.h"
#include "logging/logging.h"
#include "mqtt/ha_discovery.h"
#include "mqtt/mqtt_device_identity.h"
#include "mqtt/mqtt_topic_scheme.h"
#include "profiling/factories/profiling_unit_factory.h"
#include "utility/slugify.h"
#include "utility/transparent_string_hash.h"
#include "version/version_cmake.h"

using namespace AqualinkAutomate::Logging;

namespace AqualinkAutomate::Mqtt
{

	namespace
	{
		/// The possible states of a sensor that publishes the names of ENUM.
		template<typename ENUM>
		std::vector<std::string> EnumOptions()
		{
			const auto& names = magic_enum::enum_names<ENUM>();
			return { names.begin(), names.end() };
		}
	}
	// anonymous namespace

	HomeAssistantDiscovery::HomeAssistantDiscovery(std::shared_ptr<MqttClient> client, const Options::Mqtt::MqttSettings& settings)
		: m_Client(std::move(client))
		, m_Settings(settings)
	{
		LogInfo(Channel::Mqtt, "Home Assistant Discovery initialized");
	}

	void HomeAssistantDiscovery::ConnectPreferencesHub(const std::shared_ptr<Kernel::PreferencesHub>& preferences_hub)
	{
		m_PreferencesHub = preferences_hub;
	}

	void HomeAssistantDiscovery::ConnectCommandDispatcher(const std::shared_ptr<Interfaces::ICommandDispatcher>& command_dispatcher)
	{
		m_CommandDispatcher = command_dispatcher;
	}

	void HomeAssistantDiscovery::ConnectEnergyHub(const std::shared_ptr<Kernel::EnergyHub>& energy_hub)
	{
		m_EnergyHub = energy_hub;
	}

	void HomeAssistantDiscovery::ConnectDataHub(const std::shared_ptr<Kernel::DataHub>& data_hub)
	{
		m_DataHub = data_hub;
		LogDebug(Channel::Mqtt, "HA Discovery connected to Data Hub");
	}

	void HomeAssistantDiscovery::PublishDiscoveryConfigs()
	{
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("HomeAssistantDiscovery::PublishDiscoveryConfigs", std::source_location::current());

		// Guard the whole discovery build/publish: a single bad device (e.g. a JSON
		// build throwing) must not abort discovery for every entity, which would surface
		// in Home Assistant as silent/unavailable entities with no diagnostic trail.
		try
		{
			nlohmann::json payload;
			payload["dev"] = BuildDeviceObject();
			payload["o"] = BuildOriginObject();
			payload["availability"] = BuildAvailability();
			payload["availability_mode"] = "all";

			nlohmann::json cmps = nlohmann::json::object();
			AddTemperatureSensorComponents(cmps);
			AddSetpointComponents(cmps);
			AddChemistrySensorComponents(cmps);
			AddEnergySensorComponents(cmps);
			AddCirculationComponents(cmps);
			AddSystemComponents(cmps);
			AddAlertComponents(cmps);
			AddDynamicDeviceComponents(cmps);
			AddClimateComponents(cmps);

			// Tombstone components present last cycle but gone now so Home Assistant removes those
			// entities. Device-based discovery treats a component reduced to just its platform
			// ({"p": platform}) as a removal; this covers a relabelled/removed device (its slug-keyed
			// component vanishes) and config-gated entities (e.g. the Spa sensors on a pool-only
			// system). Record this cycle's live keys first so the tombstones themselves aren't tracked.
			Utility::StringMap<std::string> current_keys;
			for (const auto& [key, component] : cmps.items())
			{
				if (component.contains("p") && component["p"].is_string())
				{
					current_keys.try_emplace(key, component["p"].get<std::string>());
				}
			}
			for (const auto& [key, platform] : m_PublishedComponentKeys)
			{
				if (!current_keys.contains(key))
				{
					cmps[key] = nlohmann::json{ {"p", platform} };
				}
			}

			if (m_Settings.ha_child_devices)
			{
				payload["cdevs"] = ExtractChildDevices(cmps);
			}
			payload["cmps"] = std::move(cmps);

			m_PublishedComponentKeys = std::move(current_keys);

			// The payload is retained, so sending it again tells Home Assistant nothing new, but
			// makes it parse and compare every component. A cycle that carried tombstones differs
			// from the next one, so the retained copy still ends up without them.
			auto config = payload.dump();
			if (config == m_PublishedConfig)
			{
				return;
			}

			auto topic = std::format("{}/device/{}/config",
				m_Settings.ha_discovery_prefix, m_Settings.ha_device_id);
			m_Client->Publish(topic, config, /*retain=*/true);
			m_PublishedConfig = std::move(config);

			LogDebug(Channel::Mqtt, "Home Assistant device discovery payload published");
		}
		catch (const std::exception& ex) // NOSONAR(cpp:S1181) — boundary: batch guard invoked from signals2/poll; one bad device must not abort the whole discovery sweep nor escape into the emitter.
		{
			LogError(Channel::Mqtt, [&ex] { return std::format("Failed to publish HA discovery configs: {}", ex.what()); });
		}
	}

	void HomeAssistantDiscovery::PublishOnline() const
	{
		m_Client->Publish(AvailabilityTopic(), "online", /*retain=*/true);
		LogDebug(Channel::Mqtt, "Published HA availability: online");
	}

	void HomeAssistantDiscovery::ForgetPublishedConfig()
	{
		m_PublishedConfig.clear();
	}

	void HomeAssistantDiscovery::PublishPanelAvailability(bool connected)
	{
		m_Client->Publish(PanelAvailabilityTopic(), connected ? "online" : "offline", /*retain=*/true);
		LogDebug(Channel::Mqtt, [connected] { return std::format("Published HA panel availability: {}", connected ? "online" : "offline"); });
	}

	void HomeAssistantDiscovery::PublishDeviceStates()
	{
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("HomeAssistantDiscovery::PublishDeviceStates", std::source_location::current());

		auto data_hub = m_DataHub.lock();
		if (!data_hub)
		{
			return;
		}

		// Guard the whole sweep: a malformed device must not abort state publishing for
		// the remaining devices (which would leave their HA entities stuck unavailable).
		try
		{
			std::size_t device_count = 0;

			// State topics published this cycle; diffed below to clear any that vanished.
			Utility::StringSet current_state_topics;

			auto publish_device_states = [&](TopicScheme::DeviceCategory category, const std::vector<std::shared_ptr<Kernel::AuxillaryDevice>>& devices)
			{
				for (const auto& identity : IdentifyDevices(devices))
				{
					auto state_topic = m_Client->BuildTopic(TopicScheme::DeviceStateSubtopic(category, identity.slug));
					auto state = std::string(Kernel::AuxillaryTraitsTypes::ConvertStatusToString(identity.device));

					m_Client->Publish(state_topic, state, /*retain=*/true);
					current_state_topics.insert(std::move(state_topic));
					++device_count;
				}
			};

			publish_device_states(TopicScheme::DeviceCategory::Pump, data_hub->Pumps());

			publish_device_states(TopicScheme::DeviceCategory::Heater, data_hub->Heaters());

			publish_device_states(TopicScheme::DeviceCategory::Chlorinator, data_hub->Chlorinators());

			publish_device_states(TopicScheme::DeviceCategory::Auxillary, data_hub->Auxillaries());

			publish_device_states(TopicScheme::DeviceCategory::Light, data_hub->Lights());

			// Clear (empty retained payload) any state topic published last cycle that is gone now,
			// so a removed or relabelled device leaves no stale retained state behind.
			for (const auto& stale_topic : m_PublishedStateTopics)
			{
				if (!current_state_topics.contains(stale_topic))
				{
					m_Client->Publish(stale_topic, "", /*retain=*/true);
					LogDebug(Channel::Mqtt, [&stale_topic] { return std::format("Cleared retained HA state topic '{}'", stale_topic); });
				}
			}
			m_PublishedStateTopics = std::move(current_state_topics);

			LogTrace(Channel::Mqtt, [&device_count] { return std::format("Published HA device states ({} devices)", device_count); });
		}
		catch (const std::exception& ex) // NOSONAR(cpp:S1181) — boundary: batch guard invoked from signals2/poll; one malformed device must not abort the whole state sweep nor escape into the emitter.
		{
			LogError(Channel::Mqtt, [&ex] { return std::format("Failed to publish HA device states: {}", ex.what()); });
		}
	}

	void HomeAssistantDiscovery::AdoptRetainedComponents(const std::string& retained_config_payload)
	{
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("HomeAssistantDiscovery::AdoptRetainedComponents", std::source_location::current());

		if (retained_config_payload.empty())
		{
			return;
		}

		try
		{
			const auto json = nlohmann::json::parse(retained_config_payload);
			if (!json.is_object())
			{
				return;
			}

			std::size_t adopted = 0;
			auto adopt = [this, &adopted](const nlohmann::json& device)
			{
				if (!device.is_object() || !device.contains("cmps") || !device["cmps"].is_object())
				{
					return;
				}
				for (const auto& [key, component] : device["cmps"].items())
				{
					if (component.is_object() && component.contains("p") && component["p"].is_string())
					{
						m_PublishedComponentKeys.try_emplace(key, component["p"].get<std::string>());
						++adopted;
					}
				}
			};

			adopt(json);
			if (json.contains("cdevs") && json["cdevs"].is_array())
			{
				for (const auto& child_device : json["cdevs"])
				{
					adopt(child_device);
				}
			}

			LogDebug(Channel::Mqtt, [&adopted] { return std::format("Adopted {} component(s) from the retained HA discovery config", adopted); });
		}
		catch (const nlohmann::json::exception& ex)
		{
			// The retained payload is untrusted broker data: a malformed / wrong-typed
			// document surfaces here as a parse_error / type_error. Narrowed from a
			// generic catch (cpp:S1181) — a json exception is the only realistic failure.
			LogError(Channel::Mqtt, [&ex] { return std::format("Failed to adopt retained HA discovery config: {}", ex.what()); });
		}
	}

	//=========================================================================
	// Component builders
	//=========================================================================

	void HomeAssistantDiscovery::AddTemperatureSensorComponents(nlohmann::json& cmps) const
	{
		auto temperatures_topic = TemperaturesTopic();

		// Respect the installed configuration: only emit the Pool temperature when a Pool body
		// exists and the Spa temperature when a Spa body exists, so a pool-only install gets no
		// dead "Spa" entity (and vice-versa for spa-only). Until bodies are known (config not yet
		// detected) fall back to emitting both so nothing is missing during discovery. Air and
		// freeze-protect are system-wide and always emitted.
		auto [has_pool, has_spa] = ResolveBodyPresence();

		struct TempSensor
		{
			const char* name;
			const char* key;
			const char* value_template;
			bool emit;
			bool is_setting{ false };
		};

		// Sensors deliberately stay declared in °C: the payload value IS celsius,
		// and HA converts device_class=temperature SENSORS to its own configured
		// unit system for display. (Number entities are different — see
		// AddSetpointComponents.)
		//
		// The freeze protection temperature is a setting of the panel. Without a state class and in
		// the diagnostic category, other bridges do not show it as a thermometer in their apps.
		//
		// A missing reading renders as none, not '': HA ignores an empty string from an MQTT
		// sensor or number and keeps the previous value, but shows none as "unknown".
		const auto sensors = std::to_array<TempSensor>({
			{ "Pool Temperature",           "pool_temp",           "{{ value_json.pool.celsius if value_json.pool else none }}",                     has_pool },
			{ "Spa Temperature",            "spa_temp",            "{{ value_json.spa.celsius if value_json.spa else none }}",                       has_spa },
			{ "Air Temperature",            "air_temp",            "{{ value_json.air.celsius if value_json.air else none }}",                       true },
			{ "Freeze Protect Temperature", "freeze_protect_temp", "{{ value_json.freeze_protect.celsius if value_json.freeze_protect else none }}", true, true },
		});

		for (const auto& sensor : sensors)
		{
			if (!sensor.emit)
			{
				continue;
			}

			cmps[sensor.key] = {
				{"p", "sensor"},
				{"name", sensor.name},
				{"unique_id", UniqueId(sensor.key)},
				{"state_topic", temperatures_topic},
				{"value_template", sensor.value_template},
				{"device_class", "temperature"},
				{"unit_of_measurement", "\u00B0C"}
			};
			if (sensor.is_setting)
			{
				cmps[sensor.key]["entity_category"] = "diagnostic";
			}
			else
			{
				cmps[sensor.key]["state_class"] = "measurement";
			}
		}

		// Freshness companions for the three live temperatures: a timestamp sensor ("last updated")
		// and a problem binary_sensor ("stale"). The controller only reports temperatures while the
		// filter pump runs (and only for the active body on a combo system), so these let a HA user
		// see when a reading has gone old without the value disappearing.
		struct FreshnessSensor
		{
			const char* name;
			const char* key;      // value_json sub-object
			const char* id_base;  // unique-id / component-key base
			bool emit;
		};

		const std::array<FreshnessSensor, 3> freshness = {{
			{ "Pool Temperature", "pool", "pool_temp", has_pool },
			{ "Spa Temperature",  "spa",  "spa_temp",  has_spa },
			{ "Air Temperature",  "air",  "air_temp",  true },
		}};

		for (const auto& f : freshness)
		{
			if (!f.emit)
			{
				continue;
			}

			cmps[std::format("{}_updated", f.id_base)] = {
				{"p", "sensor"},
				{"name", std::format("{} Last Updated", f.name)},
				{"unique_id", UniqueId(std::format("{}_updated", f.id_base))},
				{"state_topic", temperatures_topic},
				{"value_template", std::format("{{{{ as_datetime(value_json.{0}.last_updated) if (value_json.{0} and value_json.{0}.last_updated) else none }}}}", f.key)},
				{"device_class", "timestamp"},
				{"entity_category", "diagnostic"},
				{"enabled_by_default", false}
			};

			cmps[std::format("{}_stale", f.id_base)] = {
				{"p", "binary_sensor"},
				{"name", std::format("{} Stale", f.name)},
				{"unique_id", UniqueId(std::format("{}_stale", f.id_base))},
				{"state_topic", temperatures_topic},
				{"value_template", std::format("{{{{ 'true' if (value_json.{0} and value_json.{0}.stale) else 'false' }}}}", f.key)},
				{"payload_on", "true"},
				{"payload_off", "false"},
				{"device_class", "problem"},
				{"entity_category", "diagnostic"}
			};
		}
	}

	std::pair<bool, bool> HomeAssistantDiscovery::ResolveBodyPresence() const
	{
		auto data_hub = m_DataHub.lock();
		if (!data_hub || data_hub->Bodies().empty())
		{
			// Config not yet detected - emit both so nothing is missing during discovery.
			return { true, true };
		}

		return {
			data_hub->GetBody(Kernel::BodyOfWaterIds::Pool).has_value(),
			data_hub->GetBody(Kernel::BodyOfWaterIds::Spa).has_value()
		};
	}

	HomeAssistantDiscovery::SetpointUnits HomeAssistantDiscovery::ResolveSetpointUnits() const
	{
		// The setpoint NUMBER and climate entities follow the user's Temperature_DisplayUnits
		// preference. Unlike sensors (where HA converts the declared unit to its
		// own unit system, so the \u00B0C-declared celsius payload above is correct),
		// HA presents a number entity exactly as declared \u2014 an imperial user
		// would otherwise get a 15\u201341 \u00B0C slider. HA does convert climate entities,
		// but they share the setpoint command topics with the numbers, so both must send the
		// same unit. The published payload always
		// carries both units, so switching only changes the value_template, the
		// declared unit/range, and how the inbound command value is interpreted
		// (see MqttIntegration's HA setpoint handlers). A preference change
		// republishes discovery via PreferencesHub::DisplayUnitsChangedSignal.
		const auto prefs = m_PreferencesHub.lock();
		const bool fahrenheit = prefs && (prefs->Temperature_DisplayUnits == Kernel::TemperatureUnits::Fahrenheit);

		// 15\u201341 \u00B0C \u2259 59\u2013105.8 \u00B0F
		return fahrenheit
			? SetpointUnits{ .field = "fahrenheit", .symbol = "°F", .letter = "F", .min = 59.0, .max = 106.0, .step = 1.0 }
			: SetpointUnits{ .field = "celsius", .symbol = "°C", .letter = "C", .min = 15.0, .max = 41.0, .step = 0.5 };
	}

	void HomeAssistantDiscovery::AddSetpointComponents(nlohmann::json& cmps) const
	{
		auto temperatures_topic = TemperaturesTopic();

		// Respect the installed configuration (see AddTemperatureSensorComponents).
		auto [has_pool, has_spa] = ResolveBodyPresence();

		struct SetpointEntity
		{
			const char* name;
			const char* key;
			const char* target;
			bool emit;
		};

		const auto entities = std::to_array<SetpointEntity>({
			{ "Pool Setpoint", "pool_setpoint", "pool", has_pool },
			{ "Spa Setpoint",  "spa_setpoint",  "spa",  has_spa },
		});

		const auto units = ResolveSetpointUnits();

		for (const auto& entity : entities)
		{
			if (!entity.emit)
			{
				continue;
			}

			cmps[entity.key] = {
				{"p", "number"},
				{"name", entity.name},
				{"unique_id", UniqueId(entity.key)},
				{"state_topic", temperatures_topic},
				{"value_template", std::format("{{{{ value_json.{0}.{1} if value_json.{0} else none }}}}", entity.key, units.field)},
				{"command_topic", SetpointCommandTopic(entity.target)},
				{"min", units.min},
				{"max", units.max},
				{"step", units.step},
				{"unit_of_measurement", units.symbol},
				{"device_class", "temperature"},
				{"mode", "slider"}
			};
		}

		// POOLSP2 / panel "TEMP2" maintenance setpoint -- reported only on single-body systems.
		// Exposed read-only (a sensor, not a writable number) because the POOLSP2 write path is not
		// yet validated on live hardware. The template yields none when absent, so HA shows "unknown"
		// until the panel reports it.
		cmps["pool_setpoint_2"] = {
			{"p", "sensor"},
			{"name", "Pool Setpoint 2"},
			{"unique_id", UniqueId("pool_setpoint_2")},
			{"state_topic", temperatures_topic},
			{"value_template", "{{ value_json.pool_setpoint_2.celsius if value_json.pool_setpoint_2 else none }}"},
			{"unit_of_measurement", "°C"},
			{"device_class", "temperature"},
			{"entity_category", "diagnostic"}
		};

		// POOLHT2 -- whether the TEMP2 maintenance heating is enabled. Read-only binary_sensor
		// (capture-gated decode; no command surface). Present only when the panel reports it.
		cmps["pool_heater_2_enabled"] = {
			{"p", "binary_sensor"},
			{"name", "Pool Heater 2 (TEMP2)"},
			{"unique_id", UniqueId("pool_heater_2_enabled")},
			{"state_topic", temperatures_topic},
			{"value_template", "{{ 'true' if value_json.pool_heater_2_enabled else 'false' }}"},
			{"payload_on", "true"},
			{"payload_off", "false"}
		};
	}

	void HomeAssistantDiscovery::AddChemistrySensorComponents(nlohmann::json& cmps) const
	{
		auto chemistry_topic = ChemistryTopic();

		cmps["orp"] = {
			{"p", "sensor"},
			{"name", "ORP"},
			{"unique_id", UniqueId("orp")},
			{"state_topic", chemistry_topic},
			{"value_template", "{{ value_json.orp.value_mv }}"},
			{"device_class", "voltage"},
			{"unit_of_measurement", "mV"},
			{"state_class", "measurement"}
		};

		cmps["ph"] = {
			{"p", "sensor"},
			{"name", "pH"},
			{"unique_id", UniqueId("ph")},
			{"state_topic", chemistry_topic},
			{"value_template", "{{ value_json.ph.value }}"},
			{"device_class", "ph"},
			{"state_class", "measurement"}
		};

		cmps["salt_level"] = {
			{"p", "sensor"},
			{"name", "Salt Level"},
			{"unique_id", UniqueId("salt_level")},
			{"state_topic", chemistry_topic},
			{"value_template", "{{ value_json.salt.value_ppm }}"},
			{"unit_of_measurement", "ppm"},
			{"state_class", "measurement"}
		};
	}

	void HomeAssistantDiscovery::AddEnergySensorComponents(nlohmann::json& cmps)
	{
		const auto energy_hub = m_EnergyHub.lock();
		if (!energy_hub || !energy_hub->Enabled)
		{
			return;
		}

		auto energy_topic = EnergyTopic();

		cmps["estimated_power"] = {
			{"p", "sensor"},
			{"name", "Estimated Power"},
			{"unique_id", UniqueId("estimated_power")},
			{"state_topic", energy_topic},
			{"value_template", "{{ value_json.power_w }}"},
			{"device_class", "power"},
			{"unit_of_measurement", "W"},
			{"state_class", "measurement"}
		};

		// total_increasing makes this selectable in Home Assistant's Energy dashboard.
		cmps["estimated_energy"] = {
			{"p", "sensor"},
			{"name", "Estimated Energy"},
			{"unique_id", UniqueId("estimated_energy")},
			{"state_topic", energy_topic},
			{"value_template", "{{ value_json.total_kwh }}"},
			{"device_class", "energy"},
			{"unit_of_measurement", "kWh"},
			{"state_class", "total_increasing"}
		};

		// A monetary sensor needs a currency as its unit. Home Assistant accepts only
		// state_class "total" for this device class.
		if (!energy_hub->Currency.empty())
		{
			cmps["estimated_energy_cost"] = {
				{"p", "sensor"},
				{"name", "Estimated Energy Cost"},
				{"unique_id", UniqueId("estimated_energy_cost")},
				{"state_topic", energy_topic},
				{"value_template", "{{ value_json.total_cost }}"},
				{"device_class", "monetary"},
				{"unit_of_measurement", energy_hub->Currency},
				{"state_class", "total"}
			};

			// Totals kept in memory begin again when the app restarts. Home Assistant sees
			// that in a total_increasing sensor, but takes a lower "total" as a negative
			// cost unless the time of the reset changes.
			if (energy_hub->ResetTime.has_value())
			{
				cmps["estimated_energy_cost"]["last_reset_value_template"] = "{{ value_json.last_reset }}";
			}
		}
	}

	void HomeAssistantDiscovery::AddCirculationComponents(nlohmann::json& cmps) const
	{
		auto circulation_topic = CirculationTopic();

		cmps["circulation_mode"] = {
			{"p", "sensor"},
			{"name", "Circulation Mode"},
			{"unique_id", UniqueId("circulation_mode")},
			{"state_topic", circulation_topic},
			{"value_template", "{{ value_json.mode | default(none) }}"},
			{"device_class", "enum"},
			{"options", EnumOptions<Kernel::CirculationModes>()}
		};

		// Controller operating mode (Normal / Service / TimeOut) from the configuration topic.
		// Lets an HA-only user see when the panel is in Service or Timeout (no control possible).
		cmps["equipment_mode"] = {
			{"p", "sensor"},
			{"name", "Equipment Mode"},
			{"unique_id", UniqueId("equipment_mode")},
			{"state_topic", ConfigurationTopic()},
			{"value_template", "{{ value_json.equipment_mode | default(none) }}"},
			{"device_class", "enum"},
			{"options", EnumOptions<Kernel::EquipmentMode>()},
			{"entity_category", "diagnostic"}
		};

		cmps["freeze_protection"] = {
			{"p", "binary_sensor"},
			{"name", "Freeze Protection"},
			{"unique_id", UniqueId("freeze_protection")},
			{"state_topic", ConfigurationTopic()},
			{"value_template", "{{ 'None' if value_json.freeze_protection_active is none else ('ON' if value_json.freeze_protection_active else 'OFF') }}"},
			{"payload_on", "ON"},
			{"payload_off", "OFF"},
			{"icon", "mdi:snowflake-alert"}
		};

		// How far the clock of the panel is ahead (negative: behind), from the same topic. Programs
		// that are stored in the panel start by this clock.
		cmps["panel_clock_difference"] = {
			{"p", "sensor"},
			{"name", "Panel Clock Difference"},
			{"unique_id", UniqueId("panel_clock_difference")},
			{"state_topic", ConfigurationTopic()},
			{"value_template", "{{ value_json.clock_difference_minutes | default(none) }}"},
			{"unit_of_measurement", "min"},
			{"state_class", "measurement"},
			{"entity_category", "diagnostic"},
			{"icon", "mdi:clock-alert-outline"}
		};

		cmps["spa_mode"] = {
			{"p", "binary_sensor"},
			{"name", "Spa Mode"},
			{"unique_id", UniqueId("spa_mode")},
			{"state_topic", circulation_topic},
			{"value_template", "{{ 'true' if value_json.spa_mode else 'false' }}"},
			{"payload_on", "true"},
			{"payload_off", "false"}
		};

		cmps["clean_mode"] = {
			{"p", "binary_sensor"},
			{"name", "Clean Mode"},
			{"unique_id", UniqueId("clean_mode")},
			{"state_topic", circulation_topic},
			{"value_template", "{{ 'true' if value_json.clean_mode else 'false' }}"},
			{"payload_on", "true"},
			{"payload_off", "false"}
		};

		cmps["heater_cooldown"] = {
			{"p", "binary_sensor"},
			{"name", "Heater Cooldown"},
			{"unique_id", UniqueId("heater_cooldown")},
			{"state_topic", circulation_topic},
			{"value_template", "{{ 'ON' if value_json.heater_cooldown else 'OFF' }}"},
			{"payload_on", "ON"},
			{"payload_off", "OFF"},
			{"icon", "mdi:radiator-off"}
		};

		cmps["panel_activity"] = {
			{"p", "sensor"},
			{"name", "Panel Activity"},
			{"unique_id", UniqueId("panel_activity")},
			{"state_topic", circulation_topic},
			{"value_template", "{{ value_json.panel_activity | default(none) }}"},
			{"device_class", "enum"},
			{"options", EnumOptions<Kernel::PanelActivities>()},
			{"icon", "mdi:robot-outline"}
		};

		// Writable Spa Mode switch + circulation-mode select — only for combo/dual systems where a
		// Pool AND a Spa body exist (you can switch between them). On a single-body install there is
		// nothing to toggle. The switch is the convenient pool<->spa toggle (on -> spa, off -> pool);
		// the select keeps full Pool/Spa/Spillover control. Both drive the existing
		// command/circulation/mode handler.
		auto data_hub = m_DataHub.lock();
		const bool is_dual_body = data_hub
			&& (data_hub->PoolConfiguration == Kernel::PoolConfigurations::DualBody_SharedEquipment
				|| data_hub->PoolConfiguration == Kernel::PoolConfigurations::DualBody_DualEquipment);

		if (is_dual_body)
		{
			cmps["spa_mode_switch"] = {
				{"p", "switch"},
				{"name", "Spa Mode"},
				{"unique_id", UniqueId("spa_mode_switch")},
				{"state_topic", circulation_topic},
				{"value_template", "{{ 'ON' if value_json.spa_mode else 'OFF' }}"},
				{"command_topic", CirculationCommandTopic()},
				{"payload_on", "spa"},
				{"payload_off", "pool"},
				{"state_on", "ON"},
				{"state_off", "OFF"}
			};

		}

		// With separate equipment, the pool and the spa can operate together, so a choice of one mode
		// is wrong there. The spa switch and the two pumps control such a panel.
		if (is_dual_body && !data_hub->HasSeparateEquipment())
		{
			cmps["circulation_mode_select"] = {
				{"p", "select"},
				{"name", "Circulation Mode"},
				{"unique_id", UniqueId("circulation_mode_select")},
				{"state_topic", circulation_topic},
				{"value_template", "{{ value_json.mode }}"},
				{"command_topic", CirculationCommandTopic()},
				{"options", nlohmann::json::array({"Pool", "Spa", "Spillover"})}
			};
		}
	}

	void HomeAssistantDiscovery::AddSystemComponents(nlohmann::json& cmps) const
	{
		auto system_topic = SystemStatusTopic();

		// The start time, not a running count: a count changes state on every status publish and
		// fills the Home Assistant recorder. Home Assistant shows a timestamp as "x days ago".
		cmps["uptime"] = {
			{"p", "sensor"},
			{"name", "Uptime"},
			{"unique_id", UniqueId("uptime")},
			{"state_topic", system_topic},
			{"value_template", "{{ as_datetime(value_json.started_at) if value_json.started_at else none }}"},
			{"device_class", "timestamp"},
			{"entity_category", "diagnostic"},
			{"availability", BuildAppAvailability()}
		};
	}

	namespace
	{
		/// Read a device's label trait, returning std::nullopt (so the caller skips it)
		/// when the device is null or unlabelled.
		std::optional<std::string> DeviceLabel(const std::shared_ptr<Kernel::AuxillaryDevice>& dev)
		{
			if (!dev)
			{
				return std::nullopt;
			}

			auto label = dev->AuxillaryTraits.TryGet(Kernel::AuxillaryTraitsTypes::LabelTrait{});
			if (!label.has_value())
			{
				return std::nullopt;
			}

			return label.value();
		}
	}

	void HomeAssistantDiscovery::AddDeviceSwitch(nlohmann::json& cmps, TopicScheme::DeviceCategory category,
		const DeviceIdentity& identity,
		const std::string& state_on, const std::string& state_off) const
	{
		auto key = std::format("{}_{}", TopicScheme::CategoryName(category), identity.slug);
		auto state_topic = m_Client->BuildTopic(TopicScheme::DeviceStateSubtopic(category, identity.slug));

		cmps[key] = {
			{"p", "switch"},
			{"name", identity.name},
			{"unique_id", UniqueId(key)},
			{"state_topic", state_topic},
			{"command_topic", DeviceCommandTopic(identity.slug)},
			{"payload_on", "ON"},
			{"payload_off", "OFF"},
			{"state_on", state_on},
			{"state_off", state_off}
		};
	}

	void HomeAssistantDiscovery::AddDynamicDeviceComponents(nlohmann::json& cmps)
	{
		auto data_hub = m_DataHub.lock();
		if (!data_hub)
		{
			return;
		}

		auto add_sensor = [&](TopicScheme::DeviceCategory category, const std::shared_ptr<Kernel::AuxillaryDevice>& dev)
		{
			auto label = DeviceLabel(dev);
			if (!label.has_value())
			{
				return;
			}

			auto slug = Slugify(label.value());
			auto key = std::format("{}_{}", TopicScheme::CategoryName(category), slug);
			auto state_topic = m_Client->BuildTopic(TopicScheme::DeviceStateSubtopic(category, slug));

			cmps[key] = {
				{"p", "sensor"},
				{"name", label.value()},
				{"unique_id", UniqueId(key)},
				{"state_topic", state_topic}
			};
		};

		// Pumps -> switch (Running / Off)
		for (const auto& identity : IdentifyDevices(data_hub->Pumps()))
		{
			// A pump that the app cannot match to an output of the panel has no command.
			if (Kernel::PumpTypes::Unknown == identity.device->AuxillaryTraits.TryGet(Kernel::AuxillaryTraitsTypes::PumpTypeTrait{}))
			{
				add_sensor(TopicScheme::DeviceCategory::Pump, identity.device);
			}
			else
			{
				AddDeviceSwitch(cmps, TopicScheme::DeviceCategory::Pump, identity, "Running", "Off");
			}
			AddPumpReadingComponents(cmps, identity.device);
		}

		// Chlorinators -> switch (On / Off) + extra entities reading the JSON state blob.
		for (const auto& identity : IdentifyDevices(data_hub->Chlorinators()))
		{
			AddDeviceSwitch(cmps, TopicScheme::DeviceCategory::Chlorinator, identity, "On", "Off");
			AddChlorinatorComponents(cmps, identity.device);
		}

		// Auxiliaries -> switch (On / Off)
		for (const auto& identity : IdentifyDevices(data_hub->Auxillaries()))
		{
			AddDeviceSwitch(cmps, TopicScheme::DeviceCategory::Auxillary, identity, "On", "Off");
			AddLightDescriptionComponents(cmps, std::format("aux_{}", identity.slug), identity.slug, identity.device);
		}

		// Lights. A light is a separate RS-485 colour-light controller (bus ids 0xF0-0xF4) that
		// only reports state; the aux relay that switches it is published above as its own switch.
		//
		// The sensor carries the raw multi-state value (On/Off/Enabled/Pending/Unknown) at full
		// fidelity. Beside it goes a `light` when the light is linked to its relay
		// (--jandy-light-aux-map), since the dispatcher then sends its commands there, or else a
		// read-only binary_sensor. Unknown reads as OFF on both -- the sensor is where "we do not
		// know" stays visible.
		for (const auto& dev : data_hub->Lights())
		{
			add_sensor(TopicScheme::DeviceCategory::Light, dev);

			auto label = DeviceLabel(dev);
			if (!label.has_value())
			{
				continue;
			}

			auto slug = Slugify(label.value());
			auto state_topic = m_Client->BuildTopic(TopicScheme::DeviceStateSubtopic(TopicScheme::DeviceCategory::Light, slug));

			static const std::string ON_OFF_TEMPLATE{ "{{ 'ON' if value in ['On', 'Enabled'] else 'OFF' }}" };

			if (dev->AuxillaryTraits.Has(Kernel::AuxillaryTraitsTypes::DrivingRelayTrait{}))
			{
				auto control_key = std::format("light_{}_control", slug);
				cmps[control_key] = {
					{"p", "light"},
					{"name", label.value()},
					{"unique_id", UniqueId(control_key)},
					{"state_topic", state_topic},
					{"state_value_template", ON_OFF_TEMPLATE},
					{"command_topic", DeviceCommandTopic(slug)},
					{"payload_on", "ON"},
					{"payload_off", "OFF"}
				};
			}
			else
			{
				auto on_key = std::format("light_{}_on", slug);
				cmps[on_key] = {
					{"p", "binary_sensor"},
					{"name", std::format("{} On", label.value())},
					{"unique_id", UniqueId(on_key)},
					{"state_topic", state_topic},
					{"value_template", ON_OFF_TEMPLATE},
					{"payload_on", "ON"},
					{"payload_off", "OFF"}
				};
			}

			AddLightDescriptionComponents(cmps, std::format("light_{}", slug), slug, dev);
		}

		// Heaters -> a read-only sensor (multi-state: Off/Heating/Enabled) for the detailed status,
		// PLUS a writable enable/disable switch. The switch is "on" whenever the heater is Heating
		// or Enabled (its thermostat is active); the controller decides when to actually fire (and
		// enforces its own preconditions, e.g. spa heat requires spa mode + pump - see the panel's
		// §14.3 restrictions). The underlying wire command is validated live
		// (SerialAdapterDevice::QueueHeaterCommand).
		for (const auto& dev : data_hub->Heaters())
		{
			add_sensor(TopicScheme::DeviceCategory::Heater, dev);
			AddHeaterReportComponents(cmps, dev);

			auto label = DeviceLabel(dev);
			if (!label.has_value())
			{
				continue;
			}

			auto slug = Slugify(label.value());
			auto key = std::format("heater_{}_switch", slug);
			auto state_topic = m_Client->BuildTopic(TopicScheme::DeviceStateSubtopic(TopicScheme::DeviceCategory::Heater, slug));

			cmps[key] = {
				{"p", "switch"},
				{"name", std::format("{} Enable", label.value())},
				{"unique_id", UniqueId(key)},
				{"state_topic", state_topic},
				{"value_template", "{{ 'ON' if value in ['Heating', 'Enabled'] else 'OFF' }}"},
				{"command_topic", HeaterCommandTopic(slug)},
				{"payload_on", "ON"},
				{"payload_off", "OFF"},
				{"state_on", "ON"},
				{"state_off", "OFF"}
			};
		}
	}

	void HomeAssistantDiscovery::AddClimateComponents(nlohmann::json& cmps)
	{
		auto data_hub = m_DataHub.lock();
		if (!data_hub)
		{
			return;
		}

		struct ClimateEntity
		{
			Kernel::BodyOfWaterIds body;
			const char* key;
			const char* name;
			const char* target;  // temperature field and setpoint command target
		};

		static constexpr std::array<ClimateEntity, 2> entities = {{
			{ Kernel::BodyOfWaterIds::Pool, "pool_climate", "Pool", "pool" },
			{ Kernel::BodyOfWaterIds::Spa,  "spa_climate",  "Spa",  "spa" },
		}};

		const auto units = ResolveSetpointUnits();

		for (const auto& heater : data_hub->Heaters())
		{
			const auto label = DeviceLabel(heater);
			if (!label.has_value())
			{
				continue;
			}

			const auto body = heater->AuxillaryTraits.TryGet(Kernel::AuxillaryTraitsTypes::BodyOfWaterTrait{});

			// A solar heater is shared between the bodies and has no setpoint of its own.
			const auto entity = std::ranges::find_if(entities, [&body](const ClimateEntity& e) { return body.has_value() && e.body == body.value(); });
			if (entity == entities.end() || cmps.contains(entity->key))
			{
				continue;
			}

			const auto slug = Slugify(label.value());
			const auto heater_topic = m_Client->BuildTopic(TopicScheme::DeviceStateSubtopic(TopicScheme::DeviceCategory::Heater, slug));
			const auto temperatures_topic = TemperaturesTopic();

			cmps[entity->key] = {
				{"p", "climate"},
				{"name", entity->name},
				{"unique_id", UniqueId(entity->key)},
				{"modes", nlohmann::json::array({"off", "heat"})},
				{"mode_state_topic", heater_topic},
				{"mode_state_template", "{{ {'Off': 'off', 'Heating': 'heat', 'Enabled': 'heat'}.get(value, none) }}"},
				{"mode_command_topic", HeaterCommandTopic(slug)},
				{"mode_command_template", "{{ 'ON' if value == 'heat' else 'OFF' }}"},
				{"action_topic", heater_topic},
				{"action_template", "{{ {'Off': 'off', 'Heating': 'heating', 'Enabled': 'idle'}.get(value, none) }}"},
				{"current_temperature_topic", temperatures_topic},
				{"current_temperature_template", std::format("{{{{ value_json.{0}.{1} if value_json.{0} else none }}}}", entity->target, units.field)},
				{"temperature_state_topic", temperatures_topic},
				{"temperature_state_template", std::format("{{{{ value_json.{0}_setpoint.{1} if value_json.{0}_setpoint else none }}}}", entity->target, units.field)},
				{"temperature_command_topic", SetpointCommandTopic(entity->target)},
				{"temperature_unit", units.letter},
				{"min_temp", units.min},
				{"max_temp", units.max},
				{"temp_step", units.step}
			};
		}
	}

	void HomeAssistantDiscovery::AddHeaterReportComponents(nlohmann::json& cmps, const std::shared_ptr<Kernel::AuxillaryDevice>& dev) const
	{
		const auto label = DeviceLabel(dev);
		if (!label.has_value() || !dev->AuxillaryTraits.Has(Kernel::AuxillaryTraitsTypes::HeaterReportsTrait{}))
		{
			return;
		}

		const auto slug = Slugify(label.value());

		// The fields are null while the unit is silent. "None" is the payload Home Assistant
		// reads as unknown, for a sensor and a binary_sensor alike.
		const auto running_key = std::format("heater_{}_running", slug);
		cmps[running_key] = {
			{"p", "binary_sensor"},
			{"name", std::format("{} Running", label.value())},
			{"unique_id", UniqueId(running_key)},
			{"state_topic", DeviceStateTopic(slug)},
			{"value_template", "{{ 'None' if value_json.heater_running is none else ('ON' if value_json.heater_running else 'OFF') }}"},
			{"payload_on", "ON"},
			{"payload_off", "OFF"},
			{"device_class", "running"}
		};

		// Only a heat pump can cool, and the panel has an entry of its own for it.
		if (label->contains("Heat Pump") || label->contains("Chiller"))
		{
			const auto cooling_key = std::format("heater_{}_cooling", slug);
			cmps[cooling_key] = {
				{"p", "binary_sensor"},
				{"name", std::format("{} Cooling", label.value())},
				{"unique_id", UniqueId(cooling_key)},
				{"state_topic", DeviceStateTopic(slug)},
				{"value_template", "{{ 'None' if value_json.heater_cooling is none else ('ON' if value_json.heater_cooling else 'OFF') }}"},
				{"payload_on", "ON"},
				{"payload_off", "OFF"}
			};
		}

		const auto faults_key = std::format("heater_{}_faults", slug);
		cmps[faults_key] = {
			{"p", "sensor"},
			{"name", std::format("{} Faults", label.value())},
			{"unique_id", UniqueId(faults_key)},
			{"state_topic", DeviceStateTopic(slug)},
			{"value_template", "{{ 'None' if value_json.heater_faults is none else (value_json.heater_faults | join(', ') or 'OK') }}"}
		};
	}

	void HomeAssistantDiscovery::AddLightDescriptionComponents(nlohmann::json& cmps, const std::string& key, const std::string& slug, const std::shared_ptr<Kernel::AuxillaryDevice>& dev) const
	{
		const auto label = DeviceLabel(dev);
		const auto light = dev->AuxillaryTraits.TryGet(Kernel::AuxillaryTraitsTypes::LightDescriptionTrait{});
		if (!label.has_value() || !light.has_value())
		{
			return;
		}

		// The values come from the device's JSON blob, and are null while they are not known.
		if (light->HasBrightness)
		{
			const auto brightness_key = std::format("{}_brightness", key);
			cmps[brightness_key] = {
				{"p", "sensor"},
				{"name", std::format("{} Brightness", label.value())},
				{"unique_id", UniqueId(brightness_key)},
				{"state_topic", DeviceStateTopic(slug)},
				{"value_template", "{{ value_json.brightness_percent | default(none) }}"},
				{"unit_of_measurement", "%"},
				{"state_class", "measurement"}
			};
		}

		// Not for a colour light: the panel never reports its colour.
		if (light->HasPatterns && !light->Model.has_value())
		{
			const auto pattern_key = std::format("{}_pattern", key);
			cmps[pattern_key] = {
				{"p", "sensor"},
				{"name", std::format("{} Pattern", label.value())},
				{"unique_id", UniqueId(pattern_key)},
				{"state_topic", DeviceStateTopic(slug)},
				{"value_template", "{{ value_json.light_pattern | default(none) }}"}
			};
		}

		const auto dispatcher = m_CommandDispatcher.lock();
		if (!dispatcher || !dispatcher->CanSetLight(light.value()))
		{
			return;
		}

		if (Kernel::LightTypes::Laminar == light->Type)
		{
			const auto select_key = std::format("{}_pattern_select", key);
			cmps[select_key] = {
				{"p", "select"},
				{"name", std::format("{} Pattern Selection", label.value())},
				{"unique_id", UniqueId(select_key)},
				{"state_topic", DeviceStateTopic(slug)},
				{"value_template", "{{ value_json.light_pattern | default(none) }}"},
				{"command_topic", LightCommandTopic(slug)},
				{"command_template", "{\"light_pattern\": {{ value | tojson }}}"},
				{"options", magic_enum::enum_names<Kernel::LightPatterns>()}
			};
			return;
		}

		// The template schema puts the complete request in one message. With the other schemas, Home
		// Assistant can send ON and a level as two messages, and the second one finds the app busy.
		const auto light_key = std::format("{}_light", key);
		nlohmann::json entity{
			{"p", "light"},
			{"schema", "template"},
			{"name", std::format("{} Light", label.value())},
			{"unique_id", UniqueId(light_key)},
			{"command_topic", LightCommandTopic(slug)},
			{"command_off_template", "OFF"},
			{"state_topic", DeviceStateTopic(slug)},
			{"state_template", "{{ 'on' if value_json.state == 'On' else 'off' }}"}
		};
		if (light->HasBrightness)
		{
			// Home Assistant counts the brightness from 0 to 255. The lowest level must not become 0, which is off.
			entity["brightness_template"] = "{{ ((value_json.brightness_percent | default(0, true)) * 2.55) | round | int }}";
			entity["command_on_template"] = "{% if brightness is defined %}{\"brightness_percent\": {{ [(brightness / 2.55) | round | int, 1] | max }}}{% else %}ON{% endif %}";
		}
		else
		{
			// A device can show a colour as an effect only: the panel has a list of names, and no colour values.
			entity["effect_list"] = Kernel::ColoursOf(light->Model.value());
			entity["command_on_template"] = "{% if effect is defined %}{\"light_pattern\": {{ effect | tojson }}}{% else %}ON{% endif %}";
		}
		cmps[light_key] = std::move(entity);
	}

	void HomeAssistantDiscovery::AddPumpReadingComponents(nlohmann::json& cmps, const std::shared_ptr<Kernel::AuxillaryDevice>& dev) const
	{
		const auto label = DeviceLabel(dev);
		if (!label.has_value() || !Kernel::IsVariableSpeedPump(*dev))
		{
			return;
		}

		struct PumpSensor
		{
			const char* key_suffix;
			const char* name_suffix;
			const char* value_template;
			const char* unit;
			const char* device_class;	// nullptr => Home Assistant has no class for this quantity
		};

		static constexpr std::array<PumpSensor, 3> sensors = {{
			{ "speed", "Speed", "{{ value_json.rpm }}",         "rpm",     nullptr },
			{ "power", "Power", "{{ value_json.power_watts }}", "W",       "power" },
			{ "flow",  "Flow",  "{{ value_json.flow_gpm }}",    "gal/min", "volume_flow_rate" },
		}};

		const auto slug = Slugify(label.value());

		for (const auto& sensor : sensors)
		{
			const auto key = std::format("pump_{}_{}", slug, sensor.key_suffix);

			nlohmann::json component = {
				{"p", "sensor"},
				{"name", std::format("{} {}", label.value(), sensor.name_suffix)},
				{"unique_id", UniqueId(key)},
				{"state_topic", DeviceStateTopic(slug)},
				{"value_template", sensor.value_template},
				{"unit_of_measurement", sensor.unit},
				{"state_class", "measurement"}
			};

			if (sensor.device_class != nullptr)
			{
				component["device_class"] = sensor.device_class;
			}

			cmps[key] = std::move(component);
		}
	}

	void HomeAssistantDiscovery::AddChlorinatorComponents(nlohmann::json& cmps, const std::shared_ptr<Kernel::AuxillaryDevice>& dev) const
	{
		auto label = DeviceLabel(dev);
		if (!label.has_value())
		{
			return;
		}

		auto slug = Slugify(label.value());

		// The chlorinator's rich attributes ride the full JSON status blob published by
		// MqttHub to the device topic (TopicScheme::DeviceJsonSubtopic), so these entities
		// point there via value_json templates rather than at the short-string ha/ topic.
		auto state_topic = DeviceStateTopic(slug);

		// Read-only sensors: name suffix + the value_json field they extract.
		struct ChlorinatorSensor
		{
			const char* key_suffix;
			const char* name_suffix;
			const char* value_template;
			const char* unit;        // nullptr => no unit_of_measurement
			bool measurement;        // true => state_class "measurement"
			bool diagnostic;         // true => entity_category "diagnostic"
			std::vector<std::string> options;  // the possible states, for device_class "enum"
		};

		// `generating_reason` says WHY the cell is at its current output. Without it a 0%
		// Generating reading is ambiguous in Home Assistant -- an automation cannot tell a
		// chlorinator that has been switched off from one that is configured and healthy but
		// waiting on the filter pump. `setpoint_percent` is the configured target it is
		// waiting to produce, which "Generating %" (instantaneous) never shows while idle.
		// "health_flags" shows every simultaneously-active health flag (the wire status
		// byte is a true bitfield), comma-joined since HA sensor states are scalar text;
		// "health" above stays the single worst-of-the-set value.
		static const std::array<ChlorinatorSensor, 6> sensors = {{
			{ "generating",   "Generating %",     "{{ value_json.generating_percentage | default(none) }}", "%", true, false, {} },
			{ "setpoint",     "Target %",         "{{ value_json.setpoint_percent | default(none) }}",      "%", true, false, {} },
			{ "reason",       "Output State",     "{{ value_json.generating_reason | default(none) }}", nullptr, false, false, EnumOptions<Kernel::ChlorinatorGeneratingReason>() },
			{ "boost",        "Boost Mode",       "{{ value_json.boost_mode | default(none) }}", nullptr, false, false, EnumOptions<Kernel::ChlorinatorBoostModes>() },
			{ "health",       "Health",           "{{ value_json.chlorinator_health | default(none) }}", nullptr, false, true, EnumOptions<Kernel::ChlorinatorHealth>() },
			{ "health_flags", "Active Warnings",  "{{ value_json.chlorinator_health_flags | default([]) | join(', ') }}", nullptr, false, true, {} },
		}};

		for (const auto& sensor : sensors)
		{
			auto key = std::format("chlorinator_{}_{}", slug, sensor.key_suffix);

			nlohmann::json component = {
				{"p", "sensor"},
				{"name", std::format("{} {}", label.value(), sensor.name_suffix)},
				{"unique_id", UniqueId(key)},
				{"state_topic", state_topic},
				{"value_template", sensor.value_template}
			};

			if (sensor.unit != nullptr)
			{
				component["unit_of_measurement"] = sensor.unit;
			}

			if (sensor.measurement)
			{
				component["state_class"] = "measurement";
			}

			if (sensor.diagnostic)
			{
				component["entity_category"] = "diagnostic";
			}

			if (!sensor.options.empty())
			{
				component["device_class"] = "enum";
				component["options"] = sensor.options;
			}

			cmps[key] = std::move(component);
		}

		// Output setpoints, ONE PER BODY. The panel keeps pool and spa independent -- you can run
		// the spa at 70% and the pool at 40% -- so a single control could only ever drive one of
		// them, silently.
		//
		// The pool entity keeps its original unique_id so existing Home Assistant dashboards and
		// automations survive: the old single "Generating Setpoint" already drove the pool. Its
		// value_template is CORRECTED here though -- it read `generating_percentage`, the
		// INSTANTANEOUS output, so the control snapped back to 0 whenever the cell was idle
		// instead of showing the configured target.
		auto pct_cmd_key = std::format("chlorinator_{}_pct_cmd", slug);
		cmps[pct_cmd_key] = {
			{"p", "number"},
			{"name", std::format("{} Pool Output", label.value())},
			{"unique_id", UniqueId(pct_cmd_key)},
			{"state_topic", state_topic},
			{"value_template", "{{ value_json.pool_setpoint_percent | default(none) }}"},
			{"command_topic", ChlorinatorCommandTopic("percentage")},
			{"min", 0},
			{"max", 100},
			{"step", 1},
			{"unit_of_measurement", "%"},
			{"mode", "slider"}
		};

		auto spa_pct_cmd_key = std::format("chlorinator_{}_spa_pct_cmd", slug);
		cmps[spa_pct_cmd_key] = {
			{"p", "number"},
			{"name", std::format("{} Spa Output", label.value())},
			{"unique_id", UniqueId(spa_pct_cmd_key)},
			{"state_topic", state_topic},
			{"value_template", "{{ value_json.spa_setpoint_percent | default(none) }}"},
			{"command_topic", ChlorinatorCommandTopic("spa/percentage")},
			{"min", 0},
			{"max", 100},
			{"step", 1},
			{"unit_of_measurement", "%"},
			{"mode", "slider"}
		};

		// Boost switch (command topic).
		auto boost_cmd_key = std::format("chlorinator_{}_boost_cmd", slug);
		cmps[boost_cmd_key] = {
			{"p", "switch"},
			{"name", std::format("{} Boost", label.value())},
			{"unique_id", UniqueId(boost_cmd_key)},
			{"state_topic", state_topic},
			{"value_template", "{{ value_json.boost_mode | default(none) }}"},
			{"command_topic", ChlorinatorCommandTopic("boost")},
			{"payload_on", "ON"},
			{"payload_off", "OFF"},
			{"state_on", "Boost"},
			{"state_off", "Off"}
		};
	}

	//=========================================================================
	// Helpers
	//=========================================================================

	nlohmann::json HomeAssistantDiscovery::BuildDeviceObject() const
	{
		nlohmann::json device = {
			{"identifiers", nlohmann::json::array({m_Settings.ha_device_id})},
			{"name", DEVICE_NAME},
			{"manufacturer", "Jandy / Zodiac"},
			{"sw_version", Version::VersionInfo::ProjectVersionFull()}
		};

		if (auto data_hub = m_DataHub.lock())
		{
			if (auto model = data_hub->EquipmentVersions.ModelNumber(); !model.empty())
			{
				device["model"] = model;
			}

			auto firmware = data_hub->EquipmentVersions.FirmwareRevision();
			if (!firmware.empty())
			{
				device["hw_version"] = firmware;
			}
		}

		return device;
	}

	nlohmann::json HomeAssistantDiscovery::BuildOriginObject() const
	{
		return {
			{"name", ORIGIN_NAME},
			{"sw_version", Version::VersionInfo::ProjectVersionFull()},
			{"support_url", Version::VersionInfo::ProjectHomepageURL()}
		};
	}

	nlohmann::json HomeAssistantDiscovery::BuildAvailability() const
	{
		auto availability = BuildAppAvailability();
		availability.push_back({{"topic", PanelAvailabilityTopic()}, {"payload_available", "online"}, {"payload_not_available", "offline"}});
		return availability;
	}

	nlohmann::json HomeAssistantDiscovery::BuildAppAvailability() const
	{
		return nlohmann::json::array({
			{{"topic", AvailabilityTopic()}, {"payload_available", "online"}, {"payload_not_available", "offline"}}
		});
	}

	std::string HomeAssistantDiscovery::Slugify(const std::string& input)
	{
		return Utility::Slugify(input);
	}

	std::string HomeAssistantDiscovery::UniqueId(const std::string& suffix) const
	{
		return std::format("{}_{}", m_Settings.ha_device_id, suffix);
	}

	std::string HomeAssistantDiscovery::AvailabilityTopic() const
	{
		return m_Client->BuildTopic("status/availability");
	}

	std::string HomeAssistantDiscovery::PanelAvailabilityTopic() const
	{
		return m_Client->BuildTopic("status/panel");
	}

	std::string HomeAssistantDiscovery::TemperaturesTopic() const
	{
		return m_Client->BuildTopic("pool/temperatures");
	}

	std::string HomeAssistantDiscovery::EnergyTopic() const
	{
		return m_Client->BuildTopic("pool/energy");
	}

	std::string HomeAssistantDiscovery::ChemistryTopic() const
	{
		return m_Client->BuildTopic("pool/chemistry");
	}

	std::string HomeAssistantDiscovery::CirculationTopic() const
	{
		return m_Client->BuildTopic("pool/circulation");
	}

	std::string HomeAssistantDiscovery::ConfigurationTopic() const
	{
		return m_Client->BuildTopic("pool/configuration");
	}

	std::string HomeAssistantDiscovery::SystemStatusTopic() const
	{
		return m_Client->BuildTopic("system/status");
	}

	nlohmann::json HomeAssistantDiscovery::ExtractChildDevices(nlohmann::json& cmps) const
	{
		struct ChildDevice
		{
			std::string identifier;
			std::string name;
			Utility::StringSet keys;
		};
		std::vector<ChildDevice> child_devices;

		auto heater_keys = [this](Kernel::BodyOfWaterIds body)
		{
			Utility::StringSet keys;
			if (auto data_hub = m_DataHub.lock(); data_hub)
			{
				for (const auto& heater : data_hub->Heaters())
				{
					const auto label = DeviceLabel(heater);
					if (label.has_value() && heater->AuxillaryTraits.TryGet(Kernel::AuxillaryTraitsTypes::BodyOfWaterTrait{}) == body)
					{
						const auto slug = Slugify(label.value());
						keys.insert(std::format("heater_{}", slug));
						keys.insert(std::format("heater_{}_switch", slug));
					}
				}
			}
			return keys;
		};

		for (const auto& [body, prefix, name] : { std::tuple{ Kernel::BodyOfWaterIds::Pool, "pool", "Pool" }, std::tuple{ Kernel::BodyOfWaterIds::Spa, "spa", "Spa" } })
		{
			if (!cmps.contains(std::format("{}_temp", prefix)))
			{
				continue;
			}

			auto keys = heater_keys(body);
			for (const char* suffix : { "temp", "temp_updated", "temp_stale", "setpoint", "setpoint_2", "heater_2_enabled", "climate" })
			{
				keys.insert(std::format("{}_{}", prefix, suffix));
			}
			child_devices.push_back({ std::format("{}_{}", m_Settings.ha_device_id, prefix), name, std::move(keys) });
		}

		if (auto data_hub = m_DataHub.lock(); data_hub)
		{
			for (const auto& chlorinator : data_hub->Chlorinators())
			{
				if (const auto label = DeviceLabel(chlorinator); label.has_value())
				{
					const auto switch_key = std::format("chlorinator_{}", Slugify(label.value()));
					nlohmann::json own_components = nlohmann::json::object();
					AddChlorinatorComponents(own_components, chlorinator);

					Utility::StringSet keys{ switch_key };
					for (const auto& [key, component] : own_components.items())
					{
						keys.insert(key);
					}
					child_devices.push_back({ std::format("{}_{}", m_Settings.ha_device_id, switch_key), label.value(), std::move(keys) });
				}
			}
		}

		auto result = nlohmann::json::array();
		for (const auto& child_device : child_devices)
		{
			auto child_cmps = nlohmann::json::object();
			for (const auto& key : child_device.keys)
			{
				auto it = cmps.find(key);
				if (it == cmps.end() || !it->contains("name"))
				{
					continue;  // not published, or being removed
				}

				auto component = std::move(*it);
				cmps.erase(it);

				// Home Assistant builds a new entity ID from the device name. Ask for the ID that the
				// entity has without child devices, because the companion package uses those IDs.
				const auto name = component["name"].get<std::string>();
				component["default_entity_id"] = std::format("{}.{}_{}", component["p"].get<std::string>(), Slugify(DEVICE_NAME), Slugify(name));

				// Home Assistant shows the device name before the entity name, so do not repeat it.
				if (name == child_device.name)
				{
					component["name"] = nullptr;
				}
				else if (name.starts_with(child_device.name + " "))
				{
					component["name"] = name.substr(child_device.name.size() + 1);
				}

				child_cmps[key] = std::move(component);
			}

			if (!child_cmps.empty())
			{
				result.push_back({
					{"identifiers", nlohmann::json::array({ child_device.identifier })},
					{"name", child_device.name},
					{"cmps", std::move(child_cmps)}
				});
			}
		}

		return result;
	}

	std::string HomeAssistantDiscovery::AlertStateTopic() const
	{
		return m_Client->BuildTopic(std::string{ Alerting::AlertStateSubtopic });
	}

	void HomeAssistantDiscovery::AddAlertComponents(nlohmann::json& cmps) const
	{
		// One HA binary_sensor (device_class: problem) per AlertMonitor condition.
		// All read the same consolidated state document via a per-condition
		// value_template; the AlertMonitor's MQTT sink publishes that document to
		// AlertStateTopic() on every transition.
		const auto state_topic = AlertStateTopic();

		for (const auto& condition : Alerting::AlertConditions)
		{
			const std::string key{ condition.key };

			cmps[std::format("alert_{}", key)] = {
				{ "p", "binary_sensor" },
				{ "name", std::string{ condition.friendly_name } },
				{ "unique_id", UniqueId(std::format("alert_{}", key)) },
				{ "state_topic", state_topic },
				{ "value_template", std::format("{{{{ value_json.{} }}}}", key) },
				{ "device_class", "problem" },
				{ "entity_category", "diagnostic" },
				{ "payload_on", "true" },
				{ "payload_off", "false" },
				{ "availability", BuildAppAvailability() }
			};
		}
	}

	std::string HomeAssistantDiscovery::SetpointCommandTopic(const std::string& target) const
	{
		return m_Client->BuildTopic(std::format("command/setpoint/{}", target));
	}

	std::string HomeAssistantDiscovery::DeviceCommandTopic(const std::string& slug) const
	{
		return m_Client->BuildTopic(std::format("command/device/{}", slug));
	}

	std::string HomeAssistantDiscovery::DeviceStateTopic(const std::string& slug) const
	{
		// Routed through TopicScheme so this matches the JSON-blob topic MqttHub publishes.
		return m_Client->BuildTopic(TopicScheme::DeviceJsonSubtopic(slug));
	}

	std::string HomeAssistantDiscovery::ChlorinatorCommandTopic(const std::string& command) const
	{
		return m_Client->BuildTopic(std::format("command/chlorinator/{}", command));
	}

	std::string HomeAssistantDiscovery::CirculationCommandTopic() const
	{
		return m_Client->BuildTopic("command/circulation/mode");
	}

	std::string HomeAssistantDiscovery::HeaterCommandTopic(const std::string& slug) const
	{
		return m_Client->BuildTopic(std::format("command/heater/{}", slug));
	}

	std::string HomeAssistantDiscovery::LightCommandTopic(const std::string& slug) const
	{
		return m_Client->BuildTopic(std::format("command/light/{}", slug));
	}

}
// namespace AqualinkAutomate::Mqtt
