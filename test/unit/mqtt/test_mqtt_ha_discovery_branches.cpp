#include <boost/test/unit_test.hpp>

#include <memory>
#include <optional>
#include <set>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include <boost/asio/io_context.hpp>
#include <nlohmann/json.hpp>

#include "kernel/auxillary_devices/auxillary_device.h"
#include "kernel/auxillary_traits/auxillary_traits_types.h"
#include "kernel/data_hub.h"
#include "kernel/pool_configurations.h"
#include "kernel/preferences_hub.h"
#include "mqtt/ha_discovery.h"
#include "mqtt/mqtt_client.h"
#include "options/options_mqtt_options.h"
#include "support/unit_test_mqtt_support.h"

using namespace AqualinkAutomate;

//=============================================================================
// HomeAssistantDiscovery branch tests.
//
// These complement test_mqtt_ha_discovery.cpp with the component-builder and
// retained-adoption arms it leaves unexercised: a connected preferences hub
// that is set to Celsius, the DualBody_DualEquipment / SingleBody circulation
// gates, the per-body chlorinator output numbers and remaining sensors, a
// retained config whose "cmps" is not an object or holds malformed components,
// and a device state that persists across two publish sweeps (no clear).
//=============================================================================

namespace
{
	namespace Traits = Kernel::AuxillaryTraitsTypes;

	Options::Mqtt::MqttSettings MakeDiscoverySettings()
	{
		auto s = Test::MakeMqttSettings();
		s.topic_prefix = "aqualink";
		s.home_assistant_enabled = true;
		s.ha_discovery_prefix = "homeassistant";
		s.ha_device_id = "aqualink_branch";
		return s;
	}

	constexpr const char* CONFIG_TOPIC = "homeassistant/device/aqualink_branch/config";

	std::shared_ptr<Kernel::AuxillaryDevice> MakeTypedDevice(Traits::AuxillaryTypes type, const std::string& label)
	{
		auto dev = std::make_shared<Kernel::AuxillaryDevice>();
		dev->AuxillaryTraits.Set(Traits::AuxillaryTypeTrait{}, type);
		dev->AuxillaryTraits.Set(Traits::LabelTrait{}, label);
		return dev;
	}

	// The "cmps" object of the LAST discovery config queued on the client.
	// Templated so the client's private PendingPublish type is never named.
	template <typename QueueT>
	nlohmann::json LastConfigComponents(const QueueT& queue)
	{
		nlohmann::json cmps;
		for (const auto& pending : queue)
		{
			if (pending.topic == CONFIG_TOPIC)
			{
				cmps = nlohmann::json::parse(pending.payload)["cmps"];
			}
		}
		return cmps;
	}

	template <typename QueueT>
	std::size_t CountOnTopic(const QueueT& queue, const std::string& topic)
	{
		std::size_t n = 0;
		for (const auto& pending : queue)
		{
			if (pending.topic == topic) { ++n; }
		}
		return n;
	}

	template <typename QueueT>
	bool AnyEmptyRetainedOnTopic(const QueueT& queue, const std::string& topic)
	{
		for (const auto& pending : queue)
		{
			if (pending.topic == topic && pending.payload.empty() && pending.retain) { return true; }
		}
		return false;
	}

	struct DiscoveryFixture
	{
		boost::asio::io_context ioc;
		Options::Mqtt::MqttSettings settings{ MakeDiscoverySettings() };
		std::shared_ptr<Mqtt::MqttClient> client{ std::make_shared<Mqtt::MqttClient>(ioc, settings) };
		Mqtt::HomeAssistantDiscovery ha{ client, settings };
		std::shared_ptr<Kernel::DataHub> data_hub{ std::make_shared<Kernel::DataHub>() };

		DiscoveryFixture()
		{
			ha.ConnectDataHub(data_hub);
		}

		auto& Queue() const
		{
			return Test::MqttClientPacketTest::GetPublishQueue(*client);
		}
	};
}

//=============================================================================
// Setpoint number entities: connected preferences hub set to Celsius
//=============================================================================

BOOST_FIXTURE_TEST_SUITE(TestSuite_HaDiscoveryBranches_SetpointUnits, DiscoveryFixture)

BOOST_AUTO_TEST_CASE(Test_SetpointUnits_ConnectedPrefsCelsius_DeclaresCelsiusRange)
{
	auto prefs = std::make_shared<Kernel::PreferencesHub>();
	prefs->Temperature_DisplayUnits = Kernel::TemperatureUnits::Celsius;
	ha.ConnectPreferencesHub(prefs);

	ha.PublishDiscoveryConfigs();

	auto cmps = LastConfigComponents(Queue());
	BOOST_REQUIRE(cmps.contains("pool_setpoint"));
	const auto& sp = cmps["pool_setpoint"];
	BOOST_CHECK_EQUAL(sp["p"], "number");
	BOOST_CHECK_EQUAL(sp["unit_of_measurement"], "°C");
	BOOST_CHECK_EQUAL(sp["min"].get<double>(), 15.0);
	BOOST_CHECK_EQUAL(sp["max"].get<double>(), 41.0);
	BOOST_CHECK_EQUAL(sp["step"].get<double>(), 0.5);
	BOOST_CHECK(sp["value_template"].get<std::string>().find(".celsius") != std::string::npos);
	BOOST_CHECK_EQUAL(sp["command_topic"], "aqualink/command/setpoint/pool");

	// Spa mirrors the same declared unit/range.
	BOOST_REQUIRE(cmps.contains("spa_setpoint"));
	BOOST_CHECK_EQUAL(cmps["spa_setpoint"]["unit_of_measurement"], "°C");
	BOOST_CHECK_EQUAL(cmps["spa_setpoint"]["command_topic"], "aqualink/command/setpoint/spa");
}

BOOST_AUTO_TEST_SUITE_END()

//=============================================================================
// Circulation components: dual-body (dual equipment) vs single-body gating
//=============================================================================

BOOST_FIXTURE_TEST_SUITE(TestSuite_HaDiscoveryBranches_Circulation, DiscoveryFixture)

BOOST_AUTO_TEST_CASE(Test_Circulation_DualBodySharedEquipment_EmitsSpaModeSwitchAndSelect)
{
	data_hub->ApplyPoolConfiguration(Kernel::PoolConfigurations::DualBody_SharedEquipment, Kernel::ConfigurationSource::UserSpecified);

	ha.PublishDiscoveryConfigs();

	auto cmps = LastConfigComponents(Queue());
	BOOST_REQUIRE(cmps.contains("spa_mode_switch"));
	const auto& sw = cmps["spa_mode_switch"];
	BOOST_CHECK_EQUAL(sw["p"], "switch");
	BOOST_CHECK_EQUAL(sw["command_topic"], "aqualink/command/circulation/mode");
	BOOST_CHECK_EQUAL(sw["payload_on"], "spa");
	BOOST_CHECK_EQUAL(sw["payload_off"], "pool");
	BOOST_CHECK_EQUAL(sw["state_topic"], "aqualink/pool/circulation");

	BOOST_REQUIRE(cmps.contains("circulation_mode_select"));
	const auto& sel = cmps["circulation_mode_select"];
	BOOST_CHECK_EQUAL(sel["p"], "select");
	BOOST_CHECK_EQUAL(sel["command_topic"], "aqualink/command/circulation/mode");
	BOOST_REQUIRE(sel["options"].is_array());
	BOOST_CHECK_EQUAL(sel["options"].size(), 3u);
	BOOST_CHECK_EQUAL(sel["options"][0], "Pool");
	BOOST_CHECK_EQUAL(sel["options"][1], "Spa");
	BOOST_CHECK_EQUAL(sel["options"][2], "Spillover");

	// The read-only mode sensor + the equipment-mode sensor are always present.
	BOOST_CHECK(cmps.contains("circulation_mode"));
	BOOST_CHECK_EQUAL(cmps["equipment_mode"]["state_topic"], "aqualink/pool/configuration");
}

// The pool and the spa can operate together, so there is no choice of one mode.
BOOST_AUTO_TEST_CASE(Test_Circulation_DualBodyDualEquipment_OmitsTheSelect)
{
	data_hub->ApplyPoolConfiguration(Kernel::PoolConfigurations::DualBody_DualEquipment, Kernel::ConfigurationSource::UserSpecified);

	ha.PublishDiscoveryConfigs();

	auto cmps = LastConfigComponents(Queue());
	BOOST_CHECK(cmps.contains("spa_mode_switch"));
	BOOST_CHECK(!cmps.contains("circulation_mode_select"));
	BOOST_CHECK(cmps.contains("pool_temp"));
	BOOST_CHECK(cmps.contains("spa_temp"));
}

BOOST_AUTO_TEST_CASE(Test_Circulation_SingleBody_OmitsWritableSpaModeEntities)
{
	data_hub->ApplyPoolConfiguration(Kernel::PoolConfigurations::SingleBody, Kernel::ConfigurationSource::UserSpecified);

	ha.PublishDiscoveryConfigs();

	auto cmps = LastConfigComponents(Queue());
	BOOST_CHECK(!cmps.contains("spa_mode_switch"));
	BOOST_CHECK(!cmps.contains("circulation_mode_select"));
	// The read-only binary sensors stay regardless of the body layout.
	BOOST_CHECK(cmps.contains("spa_mode"));
	BOOST_CHECK(cmps.contains("clean_mode"));
	BOOST_REQUIRE(cmps.contains("heater_cooldown"));
	BOOST_CHECK(cmps["heater_cooldown"]["value_template"].get<std::string>().contains("value_json.heater_cooldown"));
	BOOST_REQUIRE(cmps.contains("panel_activity"));
	BOOST_CHECK((cmps["panel_activity"]["options"] == nlohmann::json{ "NoActivity", "HeaterCooldown", "SolarHeatHold", "TemperatureCheck" }));
	// Pool-only: the spa temperature/setpoint entities are gated off.
	BOOST_CHECK(cmps.contains("pool_setpoint"));
	BOOST_CHECK(!cmps.contains("spa_setpoint"));
	BOOST_CHECK(!cmps.contains("spa_temp"));
}

BOOST_AUTO_TEST_SUITE_END()

//=============================================================================
// Chlorinator components: per-body output numbers + every read-only sensor
//=============================================================================

BOOST_FIXTURE_TEST_SUITE(TestSuite_HaDiscoveryBranches_Chlorinator, DiscoveryFixture)

BOOST_AUTO_TEST_CASE(Test_ChlorinatorComponents_EmitsPerBodyOutputNumbers)
{
	data_hub->Devices.Add(MakeTypedDevice(Traits::AuxillaryTypes::Chlorinator, "Salt Cell"));

	ha.PublishDiscoveryConfigs();

	auto cmps = LastConfigComponents(Queue());

	// Pool output keeps the legacy key (unique_id continuity) and drives the pool topic.
	BOOST_REQUIRE(cmps.contains("chlorinator_salt_cell_pct_cmd"));
	const auto& pool_pct = cmps["chlorinator_salt_cell_pct_cmd"];
	BOOST_CHECK_EQUAL(pool_pct["p"], "number");
	BOOST_CHECK_EQUAL(pool_pct["name"], "Salt Cell Pool Output");
	BOOST_CHECK_EQUAL(pool_pct["value_template"], "{{ value_json.pool_setpoint_percent | default(none) }}");
	BOOST_CHECK_EQUAL(pool_pct["command_topic"], "aqualink/command/chlorinator/percentage");
	BOOST_CHECK_EQUAL(pool_pct["state_topic"], "aqualink/device/salt_cell");

	// Spa output is an independent number on its own command topic.
	BOOST_REQUIRE(cmps.contains("chlorinator_salt_cell_spa_pct_cmd"));
	const auto& spa_pct = cmps["chlorinator_salt_cell_spa_pct_cmd"];
	BOOST_CHECK_EQUAL(spa_pct["p"], "number");
	BOOST_CHECK_EQUAL(spa_pct["name"], "Salt Cell Spa Output");
	BOOST_CHECK_EQUAL(spa_pct["value_template"], "{{ value_json.spa_setpoint_percent | default(none) }}");
	BOOST_CHECK_EQUAL(spa_pct["command_topic"], "aqualink/command/chlorinator/spa/percentage");
	BOOST_CHECK_EQUAL(spa_pct["min"].get<int>(), 0);
	BOOST_CHECK_EQUAL(spa_pct["max"].get<int>(), 100);
	BOOST_CHECK_EQUAL(spa_pct["step"].get<int>(), 1);
	BOOST_CHECK_EQUAL(spa_pct["unit_of_measurement"], "%");
	BOOST_CHECK_EQUAL(spa_pct["mode"], "slider");
	BOOST_CHECK_EQUAL(spa_pct["unique_id"], "aqualink_branch_chlorinator_salt_cell_spa_pct_cmd");

	// The target-% sensor is a measurement with a unit; the output-state reason is not.
	BOOST_REQUIRE(cmps.contains("chlorinator_salt_cell_setpoint"));
	BOOST_CHECK_EQUAL(cmps["chlorinator_salt_cell_setpoint"]["name"], "Salt Cell Target %");
	BOOST_CHECK_EQUAL(cmps["chlorinator_salt_cell_setpoint"]["unit_of_measurement"], "%");
	BOOST_CHECK_EQUAL(cmps["chlorinator_salt_cell_setpoint"]["state_class"], "measurement");
	BOOST_CHECK_EQUAL(cmps["chlorinator_salt_cell_setpoint"]["value_template"], "{{ value_json.setpoint_percent | default(none) }}");

	BOOST_REQUIRE(cmps.contains("chlorinator_salt_cell_reason"));
	BOOST_CHECK_EQUAL(cmps["chlorinator_salt_cell_reason"]["name"], "Salt Cell Output State");
	BOOST_CHECK_EQUAL(cmps["chlorinator_salt_cell_reason"]["value_template"], "{{ value_json.generating_reason | default(none) }}");
	BOOST_CHECK(!cmps["chlorinator_salt_cell_reason"].contains("unit_of_measurement"));
	BOOST_CHECK(!cmps["chlorinator_salt_cell_reason"].contains("state_class"));

	// The on/off switch for the chlorinator itself sits alongside its rich entities.
	BOOST_REQUIRE(cmps.contains("chlorinator_salt_cell"));
	BOOST_CHECK_EQUAL(cmps["chlorinator_salt_cell"]["p"], "switch");
	BOOST_CHECK_EQUAL(cmps["chlorinator_salt_cell"]["state_topic"], "aqualink/ha/chlorinator_salt_cell");
	BOOST_CHECK_EQUAL(cmps["chlorinator_salt_cell"]["command_topic"], "aqualink/command/device/salt_cell");
}

BOOST_AUTO_TEST_SUITE_END()

//=============================================================================
// Lights: read-only until linked to the relay that switches them
//=============================================================================

BOOST_FIXTURE_TEST_SUITE(TestSuite_HaDiscoveryBranches_Lights, DiscoveryFixture)

BOOST_AUTO_TEST_CASE(Test_Light_BecomesALightEntityWhenLinkedToItsRelay)
{
	auto light = MakeTypedDevice(Traits::AuxillaryTypes::Light, "Light 0xf0");
	data_hub->Devices.Add(light);

	ha.PublishDiscoveryConfigs();
	auto cmps = LastConfigComponents(Queue());
	BOOST_REQUIRE(cmps.contains("light_light_0xf0_on"));
	BOOST_CHECK_EQUAL(cmps["light_light_0xf0_on"]["p"], "binary_sensor");
	BOOST_CHECK(!cmps.contains("light_light_0xf0_control"));

	auto relay = MakeTypedDevice(Traits::AuxillaryTypes::Auxillary, "Pool Light");
	data_hub->Devices.Add(relay);
	light->AuxillaryTraits.Set(Traits::DrivingRelayTrait{}, relay->Id());

	ha.PublishDiscoveryConfigs();
	cmps = LastConfigComponents(Queue());
	BOOST_REQUIRE(cmps.contains("light_light_0xf0_control"));
	const auto& control = cmps["light_light_0xf0_control"];
	BOOST_CHECK_EQUAL(control["p"], "light");
	BOOST_CHECK_EQUAL(control["state_topic"], "aqualink/ha/light_light_0xf0");
	BOOST_CHECK_EQUAL(control["command_topic"], "aqualink/command/device/light_0xf0");

	// The read-only entity it replaces is reduced to its platform, which removes it from HA.
	BOOST_REQUIRE(cmps.contains("light_light_0xf0_on"));
	BOOST_CHECK_EQUAL(cmps["light_light_0xf0_on"].size(), 1u);
}

BOOST_AUTO_TEST_SUITE_END()

//=============================================================================
// Retained-config adoption: malformed "cmps" shapes
//=============================================================================

BOOST_FIXTURE_TEST_SUITE(TestSuite_HaDiscoveryBranches_AdoptRetained, DiscoveryFixture)

BOOST_AUTO_TEST_CASE(Test_AdoptRetained_CmpsNotAnObject_AdoptsNothing)
{
	ha.AdoptRetainedComponents(R"({"cmps":[{"p":"switch"},{"p":"sensor"}]})");

	ha.PublishDiscoveryConfigs();

	// Nothing was adopted, so no tombstone ({"p": platform} only) appears in the fresh config.
	auto cmps = LastConfigComponents(Queue());
	BOOST_REQUIRE(cmps.is_object());
	for (const auto& [key, component] : cmps.items())
	{
		BOOST_CHECK_MESSAGE(component.size() > 1, "unexpected tombstone for component: " + key);
	}
}

BOOST_AUTO_TEST_CASE(Test_AdoptRetained_MalformedComponents_SkippedWellFormedTombstoned)
{
	nlohmann::json retained;
	retained["cmps"]["ghost_number"] = 5;                                        // not an object
	retained["cmps"]["ghost_empty"] = nlohmann::json::object();                  // no platform
	retained["cmps"]["ghost_bad_platform"] = { {"p", 7} };                       // platform not a string
	retained["cmps"]["ghost_ok"] = { {"p", "switch"}, {"name", "Old Light"} };   // adoptable
	ha.AdoptRetainedComponents(retained.dump());

	ha.PublishDiscoveryConfigs();

	auto cmps = LastConfigComponents(Queue());
	BOOST_REQUIRE(cmps.contains("ghost_ok"));
	BOOST_CHECK_EQUAL(cmps["ghost_ok"].size(), 1u);   // tombstoned: platform only
	BOOST_CHECK_EQUAL(cmps["ghost_ok"]["p"], "switch");
	BOOST_CHECK(!cmps.contains("ghost_number"));
	BOOST_CHECK(!cmps.contains("ghost_empty"));
	BOOST_CHECK(!cmps.contains("ghost_bad_platform"));

	// A tombstone is emitted exactly once: the next cycle no longer tracks it.
	ha.PublishDiscoveryConfigs();
	BOOST_CHECK(!LastConfigComponents(Queue()).contains("ghost_ok"));
}

BOOST_AUTO_TEST_SUITE_END()

//=============================================================================
// Device states: a device that persists across sweeps is never cleared
//=============================================================================

BOOST_FIXTURE_TEST_SUITE(TestSuite_HaDiscoveryBranches_DeviceStates, DiscoveryFixture)

BOOST_AUTO_TEST_CASE(Test_PublishDeviceStates_UnchangedDevice_RepublishedNotCleared)
{
	auto pump = MakeTypedDevice(Traits::AuxillaryTypes::Pump, "Filter Pump");
	pump->AuxillaryTraits.Set(Traits::AuxillaryStatusTrait{}, Kernel::AuxillaryStatuses::On);
	data_hub->Devices.Add(pump);

	ha.PublishDeviceStates();
	ha.PublishDeviceStates();

	const std::string state_topic = "aqualink/ha/pump_filter_pump";
	BOOST_CHECK_EQUAL(CountOnTopic(Queue(), state_topic), 2u);
	BOOST_CHECK(!AnyEmptyRetainedOnTopic(Queue(), state_topic));
}

BOOST_AUTO_TEST_CASE(Test_PublishDeviceStates_RelabelledDevice_ClearsOldTopicOnly)
{
	auto aux = MakeTypedDevice(Traits::AuxillaryTypes::Auxillary, "Old Name");
	data_hub->Devices.Add(aux);
	ha.PublishDeviceStates();

	aux->AuxillaryTraits.Set(Traits::LabelTrait{}, std::string{ "New Name" });
	ha.PublishDeviceStates();

	BOOST_CHECK(AnyEmptyRetainedOnTopic(Queue(), "aqualink/ha/aux_old_name"));
	BOOST_CHECK_EQUAL(CountOnTopic(Queue(), "aqualink/ha/aux_new_name"), 1u);
	BOOST_CHECK(!AnyEmptyRetainedOnTopic(Queue(), "aqualink/ha/aux_new_name"));
}

BOOST_AUTO_TEST_SUITE_END()

//=============================================================================
// Climate entities: one per body of water that has its own heater
//=============================================================================

namespace
{
	std::shared_ptr<Kernel::AuxillaryDevice> MakeHeater(const std::string& label, std::optional<Kernel::BodyOfWaterIds> body)
	{
		using namespace Kernel::AuxillaryTraitsTypes;
		auto heater = std::make_shared<Kernel::AuxillaryDevice>();
		heater->AuxillaryTraits.Set(AuxillaryTypeTrait{}, AuxillaryTypes::Heater);
		heater->AuxillaryTraits.Set(LabelTrait{}, label);
		if (body.has_value())
		{
			heater->AuxillaryTraits.Set(BodyOfWaterTrait{}, body.value());
		}
		return heater;
	}
}

BOOST_FIXTURE_TEST_SUITE(TestSuite_HaDiscoveryBranches_Climate, DiscoveryFixture)

BOOST_AUTO_TEST_CASE(Test_Climate_PerBodyHeater_CombinesHeaterAndTemperatureTopics)
{
	data_hub->Devices.Add(MakeHeater("Pool Heat", Kernel::BodyOfWaterIds::Pool));
	data_hub->Devices.Add(MakeHeater("Spa Heat", Kernel::BodyOfWaterIds::Spa));
	ha.PublishDiscoveryConfigs();

	auto cmps = nlohmann::json::parse(Queue().back().payload)["cmps"];
	BOOST_REQUIRE(cmps.contains("pool_climate"));
	BOOST_REQUIRE(cmps.contains("spa_climate"));

	const auto& spa = cmps["spa_climate"];
	BOOST_CHECK_EQUAL(spa["p"], "climate");
	BOOST_CHECK_EQUAL(spa["name"], "Spa");
	BOOST_CHECK_EQUAL(spa["unique_id"], ha.UniqueId("spa_climate"));
	BOOST_CHECK_EQUAL(spa["modes"], nlohmann::json::array({ "off", "heat" }));
	BOOST_CHECK_EQUAL(spa["mode_state_topic"], "aqualink/ha/heater_spa_heat");
	BOOST_CHECK_EQUAL(spa["action_topic"], "aqualink/ha/heater_spa_heat");
	BOOST_CHECK_EQUAL(spa["mode_command_topic"], "aqualink/command/heater/spa_heat");
	BOOST_CHECK_EQUAL(spa["temperature_command_topic"], "aqualink/command/setpoint/spa");
	BOOST_CHECK_EQUAL(spa["current_temperature_template"], "{{ value_json.spa.celsius if value_json.spa else none }}");
	BOOST_CHECK_EQUAL(spa["temperature_state_template"], "{{ value_json.spa_setpoint.celsius if value_json.spa_setpoint else none }}");
	BOOST_CHECK_EQUAL(spa["temperature_unit"], "C");
	BOOST_CHECK_EQUAL(cmps["pool_climate"]["mode_command_topic"], "aqualink/command/heater/pool_heat");

	// The existing heater entities stay, so current automations keep working.
	BOOST_CHECK(cmps.contains("heater_spa_heat"));
	BOOST_CHECK(cmps.contains("heater_spa_heat_switch"));
}

BOOST_AUTO_TEST_CASE(Test_Climate_SharedOrUnknownBody_HasNoClimateEntity)
{
	data_hub->Devices.Add(MakeHeater("Solar Heat", Kernel::BodyOfWaterIds::Shared));
	data_hub->Devices.Add(MakeHeater("Heater", std::nullopt));
	ha.PublishDiscoveryConfigs();

	auto cmps = nlohmann::json::parse(Queue().back().payload)["cmps"];
	BOOST_CHECK(!cmps.contains("pool_climate"));
	BOOST_CHECK(!cmps.contains("spa_climate"));
}

// The climate entity and the setpoint number publish to the same command topic, which is
// interpreted in the display unit, so they must always declare the same unit and range.
BOOST_AUTO_TEST_CASE(Test_Climate_FahrenheitPreference_MatchesSetpointNumber)
{
	auto prefs = std::make_shared<Kernel::PreferencesHub>();
	prefs->Temperature_DisplayUnits = Kernel::TemperatureUnits::Fahrenheit;
	ha.ConnectPreferencesHub(prefs);
	data_hub->Devices.Add(MakeHeater("Pool Heat", Kernel::BodyOfWaterIds::Pool));
	ha.PublishDiscoveryConfigs();

	auto cmps = nlohmann::json::parse(Queue().back().payload)["cmps"];
	const auto& climate = cmps["pool_climate"];
	const auto& number = cmps["pool_setpoint"];
	BOOST_CHECK_EQUAL(climate["temperature_unit"], "F");
	BOOST_CHECK_EQUAL(climate["temperature_state_template"], number["value_template"]);
	BOOST_CHECK_EQUAL(climate["temperature_command_topic"], number["command_topic"]);
	BOOST_CHECK_EQUAL(climate["min_temp"], number["min"]);
	BOOST_CHECK_EQUAL(climate["max_temp"], number["max"]);
	BOOST_CHECK_EQUAL(climate["temp_step"], number["step"]);
}

BOOST_AUTO_TEST_SUITE_END()

//=============================================================================
// Entity details: enum options, categories, disabled by default
//=============================================================================

BOOST_FIXTURE_TEST_SUITE(TestSuite_HaDiscoveryBranches_EntityDetails, DiscoveryFixture)

BOOST_AUTO_TEST_CASE(Test_EnumSensors_ListEveryPossibleState)
{
	data_hub->Devices.Add(MakeTypedDevice(Traits::AuxillaryTypes::Chlorinator, "AquaPure"));
	ha.PublishDiscoveryConfigs();
	const auto cmps = LastConfigComponents(Queue());

	const std::vector<std::pair<std::string, std::vector<std::string>>> expected = {
		{ "circulation_mode", { "Pool", "Spa", "SpaFill", "SpaDrain", "Spillover" } },
		{ "equipment_mode", { "Normal", "Service", "TimeOut" } },
		{ "chlorinator_aquapure_reason", { "Generating", "Off", "PumpOff", "NoFlow", "Fault", "Idle", "Unknown" } },
	};
	for (const auto& [key, options] : expected)
	{
		BOOST_CHECK_EQUAL(cmps.at(key).at("device_class"), "enum");
		BOOST_CHECK_EQUAL(cmps.at(key).at("options"), nlohmann::json(options));
	}

	// Home Assistant refuses an enum sensor that has a unit or a state class, and ignores a
	// state that is not in the options. A missing value must therefore render as "None".
	for (const auto& [key, component] : cmps.items())
	{
		if (component.value("device_class", "") == "enum")
		{
			BOOST_TEST_CONTEXT(key)
			{
				BOOST_CHECK(!component.contains("unit_of_measurement"));
				BOOST_CHECK(!component.contains("state_class"));
				BOOST_CHECK(!component.at("options").empty());
				BOOST_CHECK(component.at("value_template").get<std::string>().contains("default(none)"));
			}
		}
	}
}

BOOST_AUTO_TEST_CASE(Test_SupportingEntities_AreDiagnostic)
{
	data_hub->Devices.Add(MakeTypedDevice(Traits::AuxillaryTypes::Chlorinator, "AquaPure"));
	ha.PublishDiscoveryConfigs();
	const auto cmps = LastConfigComponents(Queue());

	for (const char* key : { "equipment_mode", "alert_salt_low", "chlorinator_aquapure_health", "chlorinator_aquapure_health_flags" })
	{
		BOOST_CHECK_EQUAL(cmps.at(key).at("entity_category"), "diagnostic");
	}
	BOOST_CHECK(!cmps.at("chlorinator_aquapure_reason").contains("entity_category"));

	BOOST_CHECK_EQUAL(cmps.at("air_temp_updated").at("enabled_by_default"), false);
	BOOST_CHECK(!cmps.at("air_temp_stale").contains("enabled_by_default"));
}

BOOST_AUTO_TEST_SUITE_END()

//=============================================================================
// Child devices (opt-in, Home Assistant 2026.11 or later)
//=============================================================================

namespace
{
	struct ChildDeviceFixture : DiscoveryFixture
	{
		ChildDeviceFixture()
		{
			grouped.ConnectDataHub(data_hub);
		}

		static Options::Mqtt::MqttSettings GroupedSettings()
		{
			auto s = MakeDiscoverySettings();
			s.ha_child_devices = true;
			return s;
		}

		static nlohmann::json Payload(Mqtt::HomeAssistantDiscovery& discovery, Mqtt::MqttClient& target)
		{
			discovery.ForgetPublishedConfig();
			discovery.PublishDiscoveryConfigs();
			return nlohmann::json::parse(Test::MqttClientPacketTest::GetPublishQueue(target).back().payload);
		}

		static const nlohmann::json& Child(const nlohmann::json& payload, const std::string& name)
		{
			for (const auto& child : payload.at("cdevs"))
			{
				if (child.at("name") == name)
				{
					return child;
				}
			}
			throw std::runtime_error("no child device named " + name);
		}

		Mqtt::HomeAssistantDiscovery grouped{ client, GroupedSettings() };
	};
}

BOOST_FIXTURE_TEST_SUITE(TestSuite_HaDiscoveryBranches_ChildDevices, ChildDeviceFixture)

BOOST_AUTO_TEST_CASE(Test_ChildDevices_OffByDefault)
{
	BOOST_CHECK(!Payload(ha, *client).contains("cdevs"));
}

BOOST_AUTO_TEST_CASE(Test_ChildDevices_GroupBodiesAndChlorinators)
{
	data_hub->Devices.Add(MakeHeater("Spa Heat", Kernel::BodyOfWaterIds::Spa));
	data_hub->Devices.Add(MakeTypedDevice(Traits::AuxillaryTypes::Chlorinator, "AquaPure"));
	data_hub->Devices.Add(MakeTypedDevice(Traits::AuxillaryTypes::Chlorinator, "AquaPure 2"));
	const auto payload = Payload(grouped, *client);

	BOOST_REQUIRE_EQUAL(payload.at("cdevs").size(), 4u);

	const auto& spa = Child(payload, "Spa");
	BOOST_CHECK_EQUAL(spa.at("identifiers"), nlohmann::json::array({ "aqualink_branch_spa" }));
	BOOST_CHECK_EQUAL(spa.at("cmps").at("spa_temp").at("name"), "Temperature");
	BOOST_CHECK_EQUAL(spa.at("cmps").at("spa_temp").at("default_entity_id"), "sensor.aqualink_automate_spa_temperature");
	BOOST_CHECK_EQUAL(spa.at("cmps").at("spa_temp").at("unique_id"), ha.UniqueId("spa_temp"));
	BOOST_CHECK(spa.at("cmps").at("spa_climate").at("name").is_null());
	BOOST_CHECK_EQUAL(spa.at("cmps").at("spa_climate").at("default_entity_id"), "climate.aqualink_automate_spa");
	BOOST_CHECK(spa.at("cmps").contains("heater_spa_heat_switch"));

	// The operating modes belong to the system, not to one body.
	BOOST_CHECK(payload.at("cmps").contains("spa_mode"));
	BOOST_CHECK(payload.at("cmps").contains("air_temp"));

	// "AquaPure" must not take the components of "AquaPure 2".
	const auto& first = Child(payload, "AquaPure");
	const auto& second = Child(payload, "AquaPure 2");
	BOOST_CHECK(first.at("cmps").at("chlorinator_aquapure").at("name").is_null());
	BOOST_CHECK(!first.at("cmps").contains("chlorinator_aquapure_2_reason"));
	BOOST_CHECK_EQUAL(second.at("cmps").at("chlorinator_aquapure_2_reason").at("name"), "Output State");
	BOOST_CHECK_EQUAL(first.at("cmps").size(), second.at("cmps").size());
}

// Home Assistant rejects the whole payload if a component ID or an identifier occurs twice, and
// identifies a moved entity by its component ID and unique ID, so neither may change.
BOOST_AUTO_TEST_CASE(Test_ChildDevices_KeepEveryComponentOnce)
{
	data_hub->Devices.Add(MakeHeater("Pool Heat", Kernel::BodyOfWaterIds::Pool));
	data_hub->Devices.Add(MakeTypedDevice(Traits::AuxillaryTypes::Chlorinator, "AquaPure"));
	const auto flat = Payload(ha, *client);
	const auto payload = Payload(grouped, *client);

	std::set<std::string> identifiers{ payload.at("dev").at("identifiers").at(0).get<std::string>() };
	auto all = payload.at("cmps");
	for (const auto& child : payload.at("cdevs"))
	{
		BOOST_CHECK(identifiers.insert(child.at("identifiers").at(0).get<std::string>()).second);
		for (const auto& [key, component] : child.at("cmps").items())
		{
			BOOST_CHECK_MESSAGE(!all.contains(key), "component '" + key + "' is published twice");
			all[key] = component;
		}
	}

	BOOST_REQUIRE_EQUAL(all.size(), flat.at("cmps").size());
	for (const auto& [key, component] : flat.at("cmps").items())
	{
		BOOST_CHECK_EQUAL(all.at(key).at("unique_id"), component.at("unique_id"));
	}
}

BOOST_AUTO_TEST_CASE(Test_ChildDevices_RetainedConfigIsAdopted)
{
	data_hub->Devices.Add(MakeTypedDevice(Traits::AuxillaryTypes::Chlorinator, "AquaPure"));
	const auto retained = Payload(grouped, *client).dump();

	// The next run has no chlorinator, so its entities must be removed.
	Mqtt::HomeAssistantDiscovery next_run{ client, GroupedSettings() };
	auto empty_hub = std::make_shared<Kernel::DataHub>();
	next_run.ConnectDataHub(empty_hub);
	next_run.AdoptRetainedComponents(retained);

	const auto payload = Payload(next_run, *client);
	BOOST_CHECK_EQUAL(payload.at("cmps").at("chlorinator_aquapure_reason"), nlohmann::json({ {"p", "sensor"} }));
	BOOST_CHECK_GT(Child(payload, "Pool").at("cmps").at("pool_temp").size(), 1u);
}

BOOST_AUTO_TEST_SUITE_END()
