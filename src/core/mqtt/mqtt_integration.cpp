#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <format>
#include <iterator>
#include <memory>
#include <source_location>
#include <string_view>
#include <utility>
#include <vector>

#include <boost/uuid/string_generator.hpp>

#include <magic_enum/magic_enum.hpp>

#include "http/json/json_command_tracker.h"
#include "interfaces/icommanddispatcher.h"
#include "kernel/chemistry_controller_change.h"
#include "kernel/command_tracker.h"
#include "kernel/auxillary_traits/auxillary_traits_types.h"
#include "kernel/circulation.h"
#include "logging/logging.h"
#include "mqtt/mqtt_device_identity.h"
#include "mqtt/mqtt_integration.h"
#include "mqtt/mqtt_payload_parsing.h"
#include "profiling/factories/profiling_unit_factory.h"
#include "utility/slugify.h"
#include "utility/transparent_string_hash.h"

using namespace AqualinkAutomate::Logging;

namespace AqualinkAutomate::Mqtt
{

	namespace
	{
		/// Get current epoch time in seconds for response timestamps.
		int64_t GetTimestampSeconds()
		{
			auto now = std::chrono::system_clock::now();
			return std::chrono::duration_cast<std::chrono::seconds>(now.time_since_epoch()).count();
		}

		const std::string STATUS_SUCCESS{ "success" };
		const std::string STATUS_INVALID_VALUE{ "invalid_value" };

		/// Convert CommandResult enum to a string for MQTT responses.
		std::string CommandResultToString(Interfaces::ICommandDispatcher::CommandResult result)
		{
			using enum Interfaces::ICommandDispatcher::CommandResult;

			switch (result)
			{
			case Success:
				return STATUS_SUCCESS;
			case DeviceNotFound:
				return "device_not_found";
			case NoSerialAdapter:
				return "no_serial_adapter";
			case UnknownEquipmentType:
				return "unknown_equipment_type";
			case InvalidValue:
				return STATUS_INVALID_VALUE;
			case Busy:
				return "busy";
			case AmbiguousName:
				return "ambiguous_name";
			default:
				return "error";
			}
		}

		/// Build a standard MQTT command response JSON object.
		nlohmann::json BuildCommandResponse(const std::string& command, const std::string& status,
			const nlohmann::json& extra = nlohmann::json::object())
		{
			nlohmann::json response = {
				{"command", command},
				{"status", status},
				{"timestamp", GetTimestampSeconds()}
			};

			for (auto& [key, value] : extra.items())
			{
				response[key] = value;
			}

			return response;
		}

		/// Publishes the immediate response to a command on response/{command}. "success" means only
		/// that a controller accepted the command; its command_id links the response to the later
		/// message on response/outcome. Call Respond() straight after the dispatch: it reads the id of
		/// the most recently tracked command.
		///
		/// Holds weak_ptrs because the handlers that capture it are stored on the hub itself.
		struct CommandResponder
		{
			std::weak_ptr<MqttHub> hub;
			std::weak_ptr<Kernel::CommandTracker> tracker;

			void Respond(const std::string& command, const std::string& status, const nlohmann::json& extra) const
			{
				auto response = BuildCommandResponse(command, status, extra);

				if (const auto locked_tracker = tracker.lock(); locked_tracker && (STATUS_SUCCESS == status))
				{
					response["command_id"] = locked_tracker->LastCommandId();
				}

				if (const auto locked_hub = hub.lock())
				{
					locked_hub->PublishCustom("response/" + command, response);
				}
			}
		};

		// Payload parsing/sanitisation helpers live in mqtt_payload_parsing.h so they can be
		// unit-tested directly. Re-expose them unqualified here to keep the call sites concise.
		using PayloadParsing::ParsePayloadNumber;
		using PayloadParsing::ParsePayloadString;
		using PayloadParsing::SanitiseForLog;

		/// Body of the "device" MQTT command handler. Toggles a device by UUID (falling back to
		/// label) and publishes the outcome on response/device. Extracted from the registered
		/// lambda; behaviour is identical (the lambda just forwards its captures + payload here).
		void HandleDeviceCommand(
			const CommandResponder& responder,
			const std::weak_ptr<Interfaces::ICommandDispatcher>& weak_dispatcher,
			const nlohmann::json& payload)
		{
			LogDebug(Channel::Mqtt, "Received device command");
			try
			{
				auto dispatcher = weak_dispatcher.lock();
				if (!dispatcher)
				{
					LogWarning(Channel::Mqtt, "Command dispatcher not available");

					responder.Respond("device", "error", {{"error", "command dispatcher not available"}});
					return;
				}

				std::string device_id = payload.value("device_id", "");
				std::string action = payload.value("action", "toggle");

				if (device_id.empty())
				{
					LogWarning(Channel::Mqtt, "Device command missing device_id");
					return;
				}

				Interfaces::ICommandDispatcher::CommandResult result = Interfaces::ICommandDispatcher::CommandResult::DeviceNotFound;

				// Try parsing as UUID first, fall back to label
				try
				{
					boost::uuids::string_generator gen;
					auto uuid = gen(device_id);
					result = dispatcher->ToggleByUuid(uuid);
				}
				catch (const std::runtime_error&)
				{
					// Not a valid UUID, try as label
					result = dispatcher->ToggleByLabel(device_id);
				}

				responder.Respond("device", CommandResultToString(result), {{"device_id", device_id}, {"action", action}});
			}
			catch (const std::exception& ex)
			{
				LogError(Channel::Mqtt, std::format("Error handling device command: {}", ex.what()));
			}
		}

		/// Convert a Celsius setpoint to the system's native wire unit and dispatch it to the
		/// pool/spa. Logs the dispatch outcome for every setpoint command (Warning on failure,
		/// Debug on success) so a failed control action is never silently swallowed. Extracted
		/// verbatim from the dispatch_setpoint lambda in RegisterSetpointCommand().
		std::string DispatchSetpoint(
			const std::weak_ptr<Interfaces::ICommandDispatcher>& weak_dispatcher,
			const std::weak_ptr<Kernel::DataHub>& weak_data_hub,
			const std::string& target, double celsius_value)
		{
			auto dispatcher = weak_dispatcher.lock();
			if (!dispatcher)
			{
				LogWarning(Channel::Mqtt, std::format("Setpoint command for '{}' could not be dispatched: command dispatcher not available", target));
				return "error";
			}

			const std::optional<Kernel::PanelSetPoint> panel_set_point = (target == "freeze_protect") ? std::optional{ Kernel::PanelSetPoint::FreezeProtection }
				: (target == "pool_2") ? std::optional{ Kernel::PanelSetPoint::SecondPool }
				: std::nullopt;
			if ((target != "pool") && (target != "spa") && !panel_set_point.has_value())
			{
				LogWarning(Channel::Mqtt, std::format("Setpoint command rejected: unknown target '{}'", SanitiseForLog(target)));
				return "invalid_target";
			}

			auto data_hub = weak_data_hub.lock();

			// Convert from Celsius to the system's native unit (typically Fahrenheit), then clamp
			// to the uint8_t wire domain BEFORE the cast so an out-of-range value can never trigger
			// undefined behaviour on the double->uint8_t conversion.
			//
			// NOTE (cross-unit): WU-HTTP-RESPONSE-BUILDER introduces Utility::CelsiusToWireSetpoint
			// in a new src/core/utility/temperature_conversion.h. That header is owned by another
			// work unit and is not yet present, so the conversion + clamp are implemented defensively
			// inline here (mirroring webroute_equipment_setpoints.cpp) and should be routed through
			// the shared helper once it lands.
			const bool is_celsius = (data_hub && (data_hub->SystemTemperatureUnits() == Kernel::TemperatureUnits::Celsius));
			double wire_value = is_celsius
				? std::round(celsius_value)
				: std::round(celsius_value * 9.0 / 5.0 + 32.0);

			wire_value = std::isfinite(wire_value) ? std::clamp(wire_value, 0.0, 255.0) : 0.0;
			const auto temp_value = static_cast<uint8_t>(wire_value);

			const auto result = panel_set_point.has_value() ? dispatcher->ChangePanelSetPoint(panel_set_point.value(), temp_value)
				: (target == "pool") ? dispatcher->SetPoolSetpoint(temp_value)
				: dispatcher->SetSpaSetpoint(temp_value);

			const bool succeeded = (result == Interfaces::ICommandDispatcher::CommandResult::Success);
			const auto wire_setpoint = static_cast<unsigned int>(temp_value);
			const std::string_view result_name = magic_enum::enum_name(result);

			if (succeeded)
			{
				LogDebug(Channel::Mqtt, std::format("Setpoint command for '{}': {}C -> {} (units={}), result={}",
					target, celsius_value, wire_setpoint, is_celsius ? "C" : "F", result_name));
			}
			else
			{
				LogWarning(Channel::Mqtt, std::format("Setpoint command for '{}' failed: {}C -> {} (units={}), result={}",
					target, celsius_value, wire_setpoint, is_celsius ? "C" : "F", result_name));
			}

			return CommandResultToString(result);
		}

		/// Body of the JSON "setpoint" command handler: {"target","temperature"(celsius)}.
		/// Extracted verbatim from the registered lambda.
		void HandleSetpointCommand(
			const CommandResponder& responder,
			const std::weak_ptr<Interfaces::ICommandDispatcher>& weak_dispatcher,
			const std::weak_ptr<Kernel::DataHub>& weak_data_hub,
			const nlohmann::json& payload)
		{
			LogDebug(Channel::Mqtt, "Received setpoint command");
			try
			{
				std::string target = payload.value("target", "");
				double temperature = payload.value("temperature", 0.0);

				if (target.empty() || temperature <= 0.0)
				{
					LogWarning(Channel::Mqtt, "Setpoint command missing target or temperature");
					return;
				}

				auto status_str = DispatchSetpoint(weak_dispatcher, weak_data_hub, target, temperature);

				responder.Respond("setpoint", status_str, {{"target", target}, {"temperature", temperature}});
			}
			catch (const std::exception& ex)
			{
				LogError(Channel::Mqtt, std::format("Error handling setpoint command: {}", ex.what()));
			}
		}

		/// Body of an HA number-entity setpoint handler (setpoint/pool, setpoint/spa). The
		/// incoming value arrives in whatever unit the discovery config declared (the
		/// Temperature_DisplayUnits preference) so it is normalised to Celsius before dispatch.
		/// Extracted verbatim from the make_ha_setpoint_handler lambda.
		void HandleHaSetpointCommand(
			const CommandResponder& responder,
			const std::weak_ptr<Interfaces::ICommandDispatcher>& weak_dispatcher,
			const std::weak_ptr<Kernel::DataHub>& weak_data_hub,
			const std::weak_ptr<Kernel::PreferencesHub>& weak_prefs,
			const std::string& target,
			const nlohmann::json& payload)
		{
			LogDebug(Channel::Mqtt, std::format("Received HA {} setpoint command", target));
			try
			{
				auto temperature = ParsePayloadNumber<double>(payload, 0.0);
				if (!(temperature > 0.0))
				{
					LogWarning(Channel::Mqtt, std::format("HA {} setpoint command rejected: missing or out-of-range value '{}'",
						target, SanitiseForLog(ParsePayloadString(payload))));
					return;
				}

				auto celsius = temperature;
				if (auto prefs = weak_prefs.lock(); prefs && (prefs->Temperature_DisplayUnits == Kernel::TemperatureUnits::Fahrenheit))
				{
					celsius = (temperature - 32.0) * 5.0 / 9.0;
				}

				auto status_str = DispatchSetpoint(weak_dispatcher, weak_data_hub, target, celsius);

				responder.Respond("setpoint", status_str, {{"target", target}, {"temperature", temperature}});
			}
			catch (const std::exception& ex)
			{
				LogError(Channel::Mqtt, std::format("Error handling HA {} setpoint command: {}", target, ex.what()));
			}
		}

		/// Every device that has a device/{slug} command topic, in the order that decides which one
		/// gets the commands when two of them share a topic.
		std::vector<DeviceIdentity> CommandableDevices(const Kernel::DataHub& data_hub)
		{
			// A light can only be commanded once it is linked to the aux relay that switches it
			// (--jandy-light-aux-map); the dispatcher then sends the command to that relay.
			auto lights = data_hub.Lights();
			std::erase_if(lights, [](const auto& light) { return !light || !light->AuxillaryTraits.Has(Kernel::AuxillaryTraitsTypes::DrivingRelayTrait{}); });

			std::vector<DeviceIdentity> commandable;
			for (const auto& devices : { data_hub.Pumps(), data_hub.Chlorinators(), data_hub.Auxillaries(), lights })
			{
				auto identities = IdentifyDevices(devices);
				std::ranges::move(identities, std::back_inserter(commandable));
			}

			return commandable;
		}

		/// Every device that can have a light/{slug} command topic. The laminar controller is a light
		/// that cannot be switched, so it is not in CommandableDevices().
		std::vector<DeviceIdentity> SettableLights(const Kernel::DataHub& data_hub)
		{
			std::vector<DeviceIdentity> lights;
			for (const auto& devices : { data_hub.Auxillaries(), data_hub.Lights() })
			{
				std::ranges::copy_if(IdentifyDevices(devices), std::back_inserter(lights), [](const DeviceIdentity& identity)
				{
					const auto light = identity.device->AuxillaryTraits.TryGet(Kernel::AuxillaryTraitsTypes::LightDescriptionTrait{});
					return light.has_value() && light->IsSettable();
				});
			}
			return lights;
		}

		/// The device that has this slug now, with its name. Empty if there is none.
		std::optional<DeviceIdentity> FindDevice(const std::weak_ptr<Kernel::DataHub>& weak_data_hub, const std::string& slug, std::vector<DeviceIdentity> (*candidates)(const Kernel::DataHub&))
		{
			const auto data_hub = weak_data_hub.lock();
			if (!data_hub)
			{
				return std::nullopt;
			}

			const auto devices = candidates(*data_hub);
			const auto it = std::ranges::find(devices, slug, &DeviceIdentity::slug);
			return (it != devices.end()) ? std::optional{ *it } : std::nullopt;
		}

		/// Body of a dynamic device/{slug} command handler. Parses an ON/OFF action from the
		/// payload and dispatches it to the device that has this slug NOW: the panel can report
		/// the labels after the topic was registered.
		void HandleDynamicDeviceCommand(
			const CommandResponder& responder,
			const std::weak_ptr<Interfaces::ICommandDispatcher>& weak_dispatcher,
			const std::weak_ptr<Kernel::DataHub>& weak_data_hub,
			const std::string& slug,
			const nlohmann::json& payload)
		{
			const auto identity = FindDevice(weak_data_hub, slug, CommandableDevices);
			const auto label = identity.has_value() ? identity->name : slug;

			LogDebug(Channel::Mqtt, std::format("Received device command for '{}'", label));
			try
			{
				auto dispatcher = weak_dispatcher.lock();
				if (!dispatcher)
				{
					LogWarning(Channel::Mqtt, "Command dispatcher not available for device command");
					responder.Respond("device", "error", {{"error", "command dispatcher not available"}, {"device_id", label}});
					return;
				}

				// Parse payload: expect "ON" or "OFF" (plain text from HA switch)
				auto action_str = ParsePayloadString(payload);

				Interfaces::ICommandDispatcher::DeviceAction action = Interfaces::ICommandDispatcher::DeviceAction::Toggle;
				if (action_str == "ON")
				{
					action = Interfaces::ICommandDispatcher::DeviceAction::On;
				}
				else if (action_str == "OFF")
				{
					action = Interfaces::ICommandDispatcher::DeviceAction::Off;
				}
				else
				{
					LogWarning(Channel::Mqtt, std::format("Unknown device action payload: '{}'", SanitiseForLog(action_str)));
					responder.Respond("device", STATUS_INVALID_VALUE, {{"device_id", label}, {"action", SanitiseForLog(action_str)}});
					return;
				}

				const auto result = identity.has_value()
					? dispatcher->CommandByUuid(identity->device->Id(), action)
					: Interfaces::ICommandDispatcher::CommandResult::DeviceNotFound;

				LogDebug(Channel::Mqtt, std::format("Device command for '{}': action={}, result={}",
					label, action_str, std::to_underlying(result)));
				responder.Respond("device", CommandResultToString(result), {{"device_id", label}, {"action", action_str}});
			}
			catch (const std::exception& ex)
			{
				LogError(Channel::Mqtt, std::format("Error handling device command for '{}': {}", label, ex.what()));
			}
		}

		/// Body of a dynamic light/{slug} command handler: {"brightness_percent": 0 to 100} or
		/// {"light_pattern": name}. ON and OFF are the same as on device/{slug}, so that one Home
		/// Assistant light needs only one topic.
		void HandleLightCommand(
			const CommandResponder& responder,
			const std::weak_ptr<Interfaces::ICommandDispatcher>& weak_dispatcher,
			const std::weak_ptr<Kernel::DataHub>& weak_data_hub,
			const std::string& slug,
			const nlohmann::json& payload)
		{
			using enum Interfaces::ICommandDispatcher::CommandResult;
			constexpr double MAXIMUM_PERCENT{ 100.0 };

			const auto identity = FindDevice(weak_data_hub, slug, SettableLights);
			nlohmann::json extra{ {"device_id", identity.has_value() ? identity->name : slug} };
			try
			{
				const auto dispatcher = weak_dispatcher.lock();
				if (!dispatcher)
				{
					LogWarning(Channel::Mqtt, "Command dispatcher not available for light command");
					extra["error"] = "command dispatcher not available";
					responder.Respond("light", "error", extra);
					return;
				}

				auto result = InvalidValue;
				if (!identity.has_value())
				{
					result = DeviceNotFound;
				}
				else if (const auto action = ParsePayloadString(payload); ("ON" == action) || ("OFF" == action))
				{
					using enum Interfaces::ICommandDispatcher::DeviceAction;
					extra["action"] = action;
					result = dispatcher->CommandByUuid(identity->device->Id(), ("ON" == action) ? On : Off);
				}
				else if (const auto level = payload.find("brightness_percent"); (payload.end() != level) && level->is_number())
				{
					const auto percent = level->get<double>();
					extra["brightness_percent"] = percent;
					if ((0.0 <= percent) && (MAXIMUM_PERCENT >= percent))
					{
						result = dispatcher->SetLightLevel(identity->device->Id(), static_cast<uint8_t>(std::lround(percent)));
					}
				}
				else if (const auto pattern = payload.find("light_pattern"); (payload.end() != pattern) && pattern->is_string())
				{
					const auto name = pattern->get<std::string>();
					extra["light_pattern"] = SanitiseForLog(name);
					result = dispatcher->SetLightPattern(identity->device->Id(), name);
				}

				responder.Respond("light", CommandResultToString(result), extra);
			}
			catch (const std::exception& ex) // NOSONAR(cpp:S1181) — boundary: MQTT command-handler callback; an escaping exception would unwind into the hub's dispatch loop.
			{
				LogError(Channel::Mqtt, std::format("Error handling light command for '{}': {}", slug, ex.what()));
			}
		}

		/// Body of a dynamic heater/{slug} command handler. Parses an ON/OFF action from the
		/// payload and dispatches SetHeaterMode for the captured body of water. Extracted verbatim
		/// from the registered lambda; the captured label + body id are passed through.
		void HandleHeaterCommand(
			const CommandResponder& responder,
			const std::weak_ptr<Interfaces::ICommandDispatcher>& weak_dispatcher,
			const std::string& label,
			Kernel::BodyOfWaterIds body_id,
			const nlohmann::json& payload)
		{
			LogDebug(Channel::Mqtt, std::format("Received heater command for '{}'", label));
			try
			{
				auto dispatcher = weak_dispatcher.lock();
				if (!dispatcher)
				{
					LogWarning(Channel::Mqtt, "Command dispatcher not available for heater command");
					responder.Respond("heater", "error", {{"error", "command dispatcher not available"}, {"device_id", label}});
					return;
				}

				auto action_str = ParsePayloadString(payload);

				bool enable = false;
				if (action_str == "ON")
				{
					enable = true;
				}
				else if (action_str == "OFF")
				{
					enable = false;
				}
				else
				{
					LogWarning(Channel::Mqtt, std::format("Unknown heater action payload: '{}'", SanitiseForLog(action_str)));
					responder.Respond("heater", STATUS_INVALID_VALUE, {{"device_id", label}, {"action", SanitiseForLog(action_str)}});
					return;
				}

				auto result = dispatcher->SetHeaterMode(body_id, enable);

				LogDebug(Channel::Mqtt, std::format("Heater command for '{}': action={}, result={}",
					label, action_str, std::to_underlying(result)));
				responder.Respond("heater", CommandResultToString(result), {{"device_id", label}, {"action", action_str}});
			}
			catch (const std::exception& ex) // NOSONAR(cpp:S1181) — boundary: MQTT command-handler callback; an escaping exception would unwind into the hub's dispatch loop.
			{
				LogError(Channel::Mqtt, std::format("Error handling heater command for '{}': {}", label, ex.what()));
			}
		}
	}
	// anonymous namespace

	MqttIntegration::MqttIntegration(boost::asio::io_context& io_context, const Options::Mqtt::MqttSettings& settings)
		: m_Settings(settings)
		, m_HaSeedTimer(io_context.get_executor(), [this] { PublishDiscoveryIfSeedExpired(); })
		, m_PanelCheckTimer(io_context.get_executor(), [this]
			{
				if (IsRunning())
				{
					PublishPanelAvailabilityIfChanged();
				}
			})
	{
		if (m_Settings.enabled)
		{
			m_Hub = std::make_shared<MqttHub>(io_context, settings);
			RegisterDefaultCommands();

			if (m_Settings.home_assistant_enabled)
			{
				auto client = m_Hub->GetMqttClient();

				// Configure LWT so the broker publishes "offline" on ungraceful disconnect
				auto availability_topic = client->BuildTopic("status/availability");
				client->SetWill(availability_topic, "offline", /*retain=*/true);

				m_HaDiscovery = std::make_shared<HomeAssistantDiscovery>(client, settings);

				LogInfo(Channel::Mqtt, "MQTT Integration initialized with Home Assistant Discovery (enabled)");
			}
			else
			{
				LogInfo(Channel::Mqtt, "MQTT Integration initialized (enabled)");
			}
		}
		else
		{
			LogInfo(Channel::Mqtt, "MQTT Integration initialized (disabled)");
		}
	}

	void MqttIntegration::Start()
	{
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("MqttIntegration::Start", std::source_location::current());

		if (!m_Settings.enabled)
		{
			LogInfo(Channel::Mqtt, "MQTT is disabled, skipping start");
			return;
		}

		if (!m_Hub)
		{
			LogError(Channel::Mqtt, "MQTT Hub not initialized");
			return;
		}

		LogInfo(Channel::Mqtt, "Starting MQTT Integration");

		try
		{
			// Connect HA discovery signals before starting the hub (so we catch the first OnConnected)
			if (m_HaDiscovery)
			{
				auto ha = m_HaDiscovery;
				auto client = m_Hub->GetMqttClient();
				m_HaConfigTopic = std::format("{}/device/{}/config", m_Settings.ha_discovery_prefix, m_Settings.ha_device_id);

				// One-shot seed: when the broker replays its retained discovery config, adopt its
				// component list then publish a fresh config - any entity for a device that no longer
				// exists is tombstoned (removed from HA) rather than left as a ghost.
				m_HaConfigSeedConnection = client->OnMessageReceived.connect([this, ha](std::string_view topic, const std::string& payload)
				{
					if (m_HaSeedPending && topic == m_HaConfigTopic)
					{
						ha->AdoptRetainedComponents(payload);
						m_HaSeedPending = false;
						m_HaSeedTimer.Stop();
						ha->PublishDiscoveryConfigs();
					}
					else
					{
						WarnAboutOtherDevice(topic, payload);
					}
				});

				m_HaConnectedConnection = m_Hub->GetMqttClient()->OnConnected.connect([this, ha]()
				{
					ha->PublishOnline();
					m_PublishedPanelConnected.reset();
					PublishPanelAvailabilityIfChanged();
					m_PanelCheckTimer.StartRepeating(PANEL_CHECK_INTERVAL);
					ha->ForgetPublishedConfig();

					// Defer the first discovery publish until the existing retained config is read
					// back (so removed entities can be tombstoned). Subscribe + arm the grace window.
					m_HaSeedPending = true;
					m_HaSeedDeadline = m_SteadyNow() + HA_SEED_GRACE;
					m_HaSeedTimer.StartOnce(HA_SEED_GRACE);
					m_Hub->GetMqttClient()->Subscribe(m_HaConfigTopic, 0);
					m_Hub->GetMqttClient()->Subscribe(std::format("{}/device/+/config", m_Settings.ha_discovery_prefix), 0);

					ha->PublishDeviceStates();
				});

				m_HaDevicesConnection = m_Hub->OnDevicesPublished.connect([this, ha]()
				{
					// While seeding, hold off republishing the discovery config so we do not overwrite
					// the retained config before reading it back.
					if (!m_HaSeedPending)
					{
						ha->PublishDiscoveryConfigs();
					}
					ha->PublishDeviceStates();
					RegisterDynamicDeviceCommands();
				});
			}

			m_Hub->Start();
			LogInfo(Channel::Mqtt, "MQTT Integration started successfully");
		}
		catch (const std::exception& ex)
		{
			LogError(Channel::Mqtt, std::format("Failed to start MQTT Integration: {}", ex.what()));
		}
	}

	void MqttIntegration::Stop()
	{
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("MqttIntegration::Stop", std::source_location::current());

		if (!m_Settings.enabled || !m_Hub)
		{
			return;
		}

		LogInfo(Channel::Mqtt, "Stopping MQTT Integration");

		try
		{
			m_HaConnectedConnection.disconnect();
			m_HaDevicesConnection.disconnect();
			m_HaConfigSeedConnection.disconnect();
			m_HaSeedTimer.Stop();
			m_PanelCheckTimer.Stop();

			m_Hub->Stop();
			LogInfo(Channel::Mqtt, "MQTT Integration stopped");
		}
		catch (const std::exception& ex)
		{
			LogError(Channel::Mqtt, std::format("Error stopping MQTT Integration: {}", ex.what()));
		}
	}

	void MqttIntegration::PublishDiscoveryIfSeedExpired()
	{
		// No retained discovery config arrived within the grace window (fresh broker / first run):
		// publish discovery now so HA entities are not held back indefinitely.
		if (m_HaDiscovery && m_HaSeedPending && m_SteadyNow() >= m_HaSeedDeadline)
		{
			m_HaSeedPending = false;
			m_HaDiscovery->PublishDiscoveryConfigs();
		}
	}

	void MqttIntegration::WarnAboutOtherDevice(std::string_view topic, const std::string& payload)
	{
		const auto prefix = std::format("{}/device/", m_Settings.ha_discovery_prefix);
		constexpr std::string_view suffix{ "/config" };
		if (topic == m_HaConfigTopic || !topic.starts_with(prefix) || !topic.ends_with(suffix) || topic.size() <= prefix.size() + suffix.size())
		{
			return;
		}

		// Any device on the broker can publish here, so parse without exceptions and check types.
		const auto config = nlohmann::json::parse(payload, nullptr, /*allow_exceptions=*/false);
		const auto origin_name = nlohmann::json::json_pointer("/o/name");
		if (!config.is_object() || !config.contains(origin_name) || config.at(origin_name) != HomeAssistantDiscovery::ORIGIN_NAME)
		{
			return;
		}

		const std::string device_id{ topic.substr(prefix.size(), topic.size() - prefix.size() - suffix.size()) };
		if (!m_OtherDevicesReported.insert(device_id).second)
		{
			return;
		}

		LogWarning(Channel::Mqtt, std::format(
			"Another Aqualink Automate device, '{}', is registered for Home Assistant discovery on this broker; this one is '{}'. "
			"If it is left over from an earlier installation, set the Home Assistant device ID to '{}' to take over its entities and their history, "
			"or delete the old device in Home Assistant. If you run two installations, ignore this message.",
			PayloadParsing::SanitiseForLog(device_id), m_Settings.ha_device_id, PayloadParsing::SanitiseForLog(device_id)));
	}

	void MqttIntegration::PublishPanelAvailabilityIfChanged()
	{
		if (!m_HaDiscovery)
		{
			return;
		}

		const bool connected = !m_PanelConnected || m_PanelConnected();
		if (m_PublishedPanelConnected != connected)
		{
			m_HaDiscovery->PublishPanelAvailability(connected);
			m_PublishedPanelConnected = connected;
		}
	}

	bool MqttIntegration::IsEnabled() const
	{
		return m_Settings.enabled;
	}

	bool MqttIntegration::IsRunning() const
	{
		return m_Hub && m_Hub->IsRunning();
	}

	void MqttIntegration::ConnectHubs(Kernel::HubLocator& hub_locator)
	{
		// Resolve each hub independently (TryFind never throws) so a single missing hub does
		// not abort the whole connect and silently leave the integration unconnected. A missing
		// hub is logged at Error stating which capability is degraded.
		auto data_hub = hub_locator.TryFind<Kernel::DataHub>();
		auto equipment_hub = hub_locator.TryFind<Kernel::EquipmentHub>();
		auto statistics_hub = hub_locator.TryFind<Kernel::StatisticsHub>();
		auto preferences_hub = hub_locator.TryFind<Kernel::PreferencesHub>();

		auto command_dispatcher = hub_locator.TryFind<Interfaces::ICommandDispatcher>();

		if (!data_hub)
		{
			LogError(Channel::Mqtt, "DataHub not found via locator; MQTT integration degraded (no pool/temperature data published, no device commands)");
		}

		if (!equipment_hub)
		{
			LogError(Channel::Mqtt, "EquipmentHub not found via locator; MQTT integration degraded (no equipment status published)");
		}

		if (!statistics_hub)
		{
			LogError(Channel::Mqtt, "StatisticsHub not found via locator; MQTT integration degraded (no statistics published)");
		}

		if (!command_dispatcher)
		{
			LogError(Channel::Mqtt, "ICommandDispatcher not found via locator; MQTT integration degraded (inbound control commands will be rejected)");
		}

		if (!preferences_hub)
		{
			LogError(Channel::Mqtt, "PreferencesHub not found via locator; MQTT integration degraded (HA setpoint entities stay Celsius regardless of the display-units preference)");
		}

		ConnectHubs(data_hub, equipment_hub, statistics_hub, preferences_hub, command_dispatcher);
	}

	void MqttIntegration::ConnectHubs(
		const std::shared_ptr<Kernel::DataHub>& data_hub,
		const std::shared_ptr<Kernel::EquipmentHub>& equipment_hub,
		const std::shared_ptr<Kernel::StatisticsHub>& statistics_hub,
		const std::shared_ptr<Kernel::PreferencesHub>& preferences_hub,
		const std::shared_ptr<Interfaces::ICommandDispatcher>& command_dispatcher)
	{
		m_CommandDispatcher = command_dispatcher;
		m_DataHub = data_hub;
		m_EquipmentHub = equipment_hub;
		m_StatisticsHub = statistics_hub;
		m_PreferencesHub = preferences_hub;

		if (m_Hub)
		{
			if (data_hub)
			{
				m_Hub->ConnectDataHub(data_hub);
			}

			if (equipment_hub)
			{
				m_Hub->ConnectEquipmentHub(equipment_hub);
			}

			if (statistics_hub)
			{
				m_Hub->ConnectStatisticsHub(statistics_hub);
			}

			if (m_HaDiscovery && data_hub)
			{
				m_HaDiscovery->ConnectDataHub(data_hub);
			}

			if (m_HaDiscovery && command_dispatcher)
			{
				m_HaDiscovery->ConnectCommandDispatcher(command_dispatcher);
			}

			if (m_HaDiscovery && preferences_hub)
			{
				m_HaDiscovery->ConnectPreferencesHub(preferences_hub);

				// The setpoint number entities' declared unit/range follow the
				// display-units preference, so a change must republish the
				// (retained) discovery configs for HA to pick it up.
				m_PrefsUnitsConnection = preferences_hub->DisplayUnitsChangedSignal.connect([this]()
				{
					if (m_HaDiscovery)
					{
						LogInfo(Channel::Mqtt, "Temperature display units changed; republishing Home Assistant discovery configs");
						m_HaDiscovery->PublishDiscoveryConfigs();
					}
				});
			}

			// Re-register the device command now that the command dispatcher is available
			RegisterDeviceCommand();
			RegisterSetpointCommand();

			LogDebug(Channel::Mqtt, "MQTT Integration connected to system hubs");
		}
	}

	void MqttIntegration::ConnectEnergyHub(const std::shared_ptr<Kernel::EnergyHub>& energy_hub)
	{
		if (!m_Hub || !energy_hub)
		{
			return;
		}

		m_Hub->ConnectEnergyHub(energy_hub);

		if (m_HaDiscovery)
		{
			m_HaDiscovery->ConnectEnergyHub(energy_hub);
			m_EnergyConnection = energy_hub->AvailabilityChangedSignal.connect([this]()
			{
				LogInfo(Channel::Mqtt, "Energy settings changed; republishing Home Assistant discovery configs");
				m_HaDiscovery->PublishDiscoveryConfigs();
			});
		}
	}

	std::shared_ptr<MqttHub> MqttIntegration::GetMqttHub() const
	{
		return m_Hub;
	}

	void MqttIntegration::RegisterDefaultCommands()
	{
		if (!m_Hub)
		{
			return;
		}

		// Capture a weak_ptr to the hub, NOT a shared_ptr: every handler registered here is
		// stored in the hub's own m_CommandHandlers map, so a shared_ptr capture forms a
		// self-owning cycle (hub -> handler -> hub) that keeps the hub - and its MqttClient -
		// alive to process exit (this was the source of the CRT "Detected memory leaks!" dump).
		// The handler only ever runs while the hub is dispatching it, so lock() always succeeds.
		std::weak_ptr<MqttHub> weak_hub = m_Hub;

		// Register status command - republishes all status
		m_Hub->RegisterCommand("status",
			[weak_hub](std::string_view /*topic*/, const nlohmann::json& /*payload*/)
			{
				LogDebug(Channel::Mqtt, "Received status command");
				try
				{
					if (auto hub = weak_hub.lock()) { hub->PublishAllStatus(); }
				}
				catch (const std::exception& ex)
				{
					LogError(Channel::Mqtt, std::format("Error handling status command: {}", ex.what()));
				}
			});

		// NOTE: the "device" command is intentionally NOT registered here. It is registered in
		// RegisterDeviceCommand() once the command dispatcher is available (after ConnectHubs).
		// The previous placeholder handler here only ever echoed "acknowledged" without acting,
		// and was immediately overwritten by RegisterDeviceCommand(), so it was dead code.

		// Register refresh command - forces status refresh
		m_Hub->RegisterCommand("refresh",
			[weak_hub](const std::string& /*topic*/, const nlohmann::json& /*payload*/)
			{
				LogDebug(Channel::Mqtt, "Received refresh command");
				try
				{
					if (auto hub = weak_hub.lock())
					{
						hub->PublishAllStatus();

						auto response = BuildCommandResponse("refresh", "completed");
						hub->PublishCustom("response/refresh", response);
					}
				}
				catch (const std::exception& ex)
				{
					LogError(Channel::Mqtt, std::format("Error handling refresh command: {}", ex.what()));
				}
			});

		LogDebug(Channel::Mqtt, "Registered default MQTT command handlers");
	}

	void MqttIntegration::ConnectCommandTracker(const std::shared_ptr<Kernel::CommandTracker>& command_tracker)
	{
		m_CommandTracker = command_tracker;
		m_CommandFinishedConnection.disconnect();

		if (!m_Hub || !command_tracker)
		{
			return;
		}

		m_CommandFinishedConnection = command_tracker->CommandFinishedSignal.connect([this](const Kernel::TrackedCommand& command)
		{
			m_Hub->PublishCustom("response/outcome", nlohmann::json(command));
		});

		// The handlers hold the tracker that they were registered with, so register them again.
		RegisterDeviceCommand();
		RegisterSetpointCommand();
	}

	void MqttIntegration::RegisterDeviceCommand()
	{
		if (!m_Hub)
		{
			return;
		}

		// weak_ptr capture (see RegisterDefaultCommands): the handler is stored on the hub, so a
		// shared_ptr capture would form a hub -> handler -> hub retain cycle.
		const CommandResponder responder{ m_Hub, m_CommandTracker };
		std::weak_ptr<Interfaces::ICommandDispatcher> weak_dispatcher = m_CommandDispatcher;

		m_Hub->RegisterCommand("device",
			[responder, weak_dispatcher](std::string_view /*topic*/, const nlohmann::json& payload)
			{
				HandleDeviceCommand(responder, weak_dispatcher, payload);
			});

		LogDebug(Channel::Mqtt, "Registered device command handler with dispatcher");
	}

	void MqttIntegration::RegisterSetpointCommand()
	{
		if (!m_Hub)
		{
			return;
		}

		// weak_ptr capture (see RegisterDefaultCommands): the handlers are stored on the hub, so a
		// shared_ptr capture would form a hub -> handler -> hub retain cycle.
		const CommandResponder responder{ m_Hub, m_CommandTracker };
		std::weak_ptr<Interfaces::ICommandDispatcher> weak_dispatcher = m_CommandDispatcher;
		std::weak_ptr<Kernel::DataHub> weak_data_hub = m_DataHub;

		// JSON command handler: {"target": "pool"|"spa", "temperature": <celsius>}
		m_Hub->RegisterCommand("setpoint",
			[responder, weak_dispatcher, weak_data_hub](std::string_view /*topic*/, const nlohmann::json& payload)
			{
				HandleSetpointCommand(responder, weak_dispatcher, weak_data_hub, payload);
			});

		// HA number entity handlers: plain text number on setpoint/pool and setpoint/spa.
		// Both publish DispatchSetpoint's result so the outcome is never discarded
		// (DispatchSetpoint itself also logs the CommandResult, escalating to Warning on failure).
		//
		// The incoming value arrives in whatever unit the discovery config declared for the
		// number entity — the Temperature_DisplayUnits preference (see AddSetpointComponents) —
		// so it is normalised to the Celsius that DispatchSetpoint expects. Read at command
		// time, matching the discovery config that a preference change republishes.
		std::weak_ptr<Kernel::PreferencesHub> weak_prefs = m_PreferencesHub;
		auto make_ha_setpoint_handler = [responder, weak_dispatcher, weak_data_hub, weak_prefs](const std::string& target)
		{
			return [responder, weak_dispatcher, weak_data_hub, weak_prefs, target](std::string_view /*topic*/, const nlohmann::json& payload)
			{
				HandleHaSetpointCommand(responder, weak_dispatcher, weak_data_hub, weak_prefs, target, payload);
			};
		};

		m_Hub->RegisterCommand("setpoint/pool", make_ha_setpoint_handler("pool"));
		m_Hub->RegisterCommand("setpoint/spa", make_ha_setpoint_handler("spa"));

		LogDebug(Channel::Mqtt, "Registered setpoint command handlers");
	}

	void MqttIntegration::RegisterDynamicDeviceCommands()
	{
		if (!m_Hub)
		{
			return;
		}

		auto data_hub = m_DataHub.lock();
		if (!data_hub)
		{
			return;
		}

		const CommandResponder responder{ m_Hub, m_CommandTracker };
		std::weak_ptr<Interfaces::ICommandDispatcher> weak_dispatcher = m_CommandDispatcher;

		// The name that claimed each command topic in this pass. Two devices can still share a topic
		// (for example a light and a circuit with similar labels). The first device gets the
		// commands, so tell the user to rename one.
		Utility::StringMap<std::string> claimed_topics;

		for (const auto& identity : CommandableDevices(*data_hub))
		{
			const auto command_key = std::format("device/{}", identity.slug);
			if (auto [it, claimed] = claimed_topics.try_emplace(command_key, identity.name); !claimed)
			{
				if (it->second != identity.name)
				{
					LogWarning(Channel::Mqtt, std::format(
						"MQTT device-command slug collision: labels '{}' and '{}' both map to topic 'command/{}'; only '{}' is controllable via that topic. Rename one device.",
						it->second, identity.name, command_key, it->second));
				}
				continue;
			}

			if (m_Hub->HasCommand(command_key))
			{
				continue;
			}

			m_Hub->RegisterCommand(command_key,
				[responder, weak_dispatcher, weak_data_hub = m_DataHub, slug = identity.slug](std::string_view /*topic*/, const nlohmann::json& payload)
				{
					HandleDynamicDeviceCommand(responder, weak_dispatcher, weak_data_hub, slug, payload);
				});
		}

		// A device can be reported as a light after its device topic was registered.
		for (const auto& identity : SettableLights(*data_hub))
		{
			const auto command_key = std::format("light/{}", identity.slug);
			if (m_Hub->HasCommand(command_key))
			{
				continue;
			}

			m_Hub->RegisterCommand(command_key,
				[responder, weak_dispatcher, weak_data_hub = m_DataHub, slug = identity.slug](std::string_view /*topic*/, const nlohmann::json& payload)
				{
					HandleLightCommand(responder, weak_dispatcher, weak_data_hub, slug, payload);
				});
		}

		// Heater enable/disable handlers. Heaters are not actuated through the generic
		// device/{slug} -> CommandByLabel/DeviceActuator path (that drives aux relays / pumps);
		// they get a dedicated heater/{slug} -> SetHeaterMode(body, on/off) route. The heater's
		// body of water (Pool/Spa, or Shared for solar) is captured at registration from its
		// BodyOfWaterTrait so the handler maps straight to the right RSSA heater command.
		auto register_heater = [&](const std::shared_ptr<Kernel::AuxillaryDevice>& dev)
		{
			if (!dev)
			{
				return;
			}

			auto label_opt = dev->AuxillaryTraits.TryGet(Kernel::AuxillaryTraitsTypes::LabelTrait{});
			auto body_opt = dev->AuxillaryTraits.TryGet(Kernel::AuxillaryTraitsTypes::BodyOfWaterTrait{});
			if (!label_opt.has_value() || !body_opt.has_value())
			{
				LogDebug(Channel::Mqtt, "Skipping heater command registration for heater with no label/body trait");
				return;
			}

			const auto& label = label_opt.value();
			const auto body_id = body_opt.value();
			auto command_key = std::format("heater/{}", Utility::Slugify(label));

			if (m_Hub->HasCommand(command_key))
			{
				return;
			}

			m_Hub->RegisterCommand(command_key,
				[responder, weak_dispatcher, label, body_id](std::string_view /*topic*/, const nlohmann::json& payload)
				{
					HandleHeaterCommand(responder, weak_dispatcher, label, body_id, payload);
				});
		};

		for (const auto& dev : data_hub->Heaters())
		{
			register_heater(dev);
		}

		// Chlorinator-specific command handlers
		// The panel keeps INDEPENDENT pool and spa chlorinator setpoints, so there is a topic per
		// body. `chlorinator/percentage` is kept as-is and drives the POOL -- which is what it has
		// always done -- so existing automations are unaffected.
		const auto register_percentage_command = [this, responder, weak_dispatcher](const std::string& command_key, Kernel::BodyOfWaterIds body)
		{
			if (m_Hub->HasCommand(command_key))
			{
				return;
			}

			m_Hub->RegisterCommand(command_key,
				[responder, weak_dispatcher, body](const std::string& /*topic*/, const nlohmann::json& payload)
				{
					LogDebug(Channel::Mqtt, [body]() { return std::format("Received {} chlorinator percentage command", magic_enum::enum_name(body)); });
					try
					{
						auto dispatcher = weak_dispatcher.lock();
						if (!dispatcher)
						{
							LogWarning(Channel::Mqtt, "Command dispatcher not available for chlorinator percentage");
							responder.Respond("chlorinator", "error", {{"error", "command dispatcher not available"}});
							return;
						}

						// A payload that is not a number must not read as 0, which would stop the output.
						constexpr std::uint8_t MAX_PERCENTAGE{ 100 };
						constexpr std::uint8_t NOT_A_PERCENTAGE{ 255 };
						const auto percentage = ParsePayloadNumber<std::uint8_t>(payload, NOT_A_PERCENTAGE);
						if (percentage > MAX_PERCENTAGE)
						{
							LogWarning(Channel::Mqtt, std::format("Chlorinator percentage command rejected: '{}'", SanitiseForLog(ParsePayloadString(payload))));
							responder.Respond("chlorinator", STATUS_INVALID_VALUE, {{"body", std::string{ magic_enum::enum_name(body) }}});
							return;
						}

						auto result = dispatcher->SetChlorinatorPercentage(percentage, body);
						LogDebug(Channel::Mqtt, [body, percentage, result]() { return std::format("Chlorinator {} percentage command: {}%, result={}", magic_enum::enum_name(body), static_cast<unsigned int>(percentage), std::to_underlying(result)); });
						responder.Respond("chlorinator", CommandResultToString(result),
							{{"body", std::string{ magic_enum::enum_name(body) }}, {"percentage", static_cast<unsigned int>(percentage)}});
					}
					catch (const std::exception& ex)
					{
						LogError(Channel::Mqtt, std::format("Error handling chlorinator percentage command: {}", ex.what()));
					}
				});
		};

		register_percentage_command("chlorinator/percentage", Kernel::BodyOfWaterIds::Pool);
		register_percentage_command("chlorinator/pool/percentage", Kernel::BodyOfWaterIds::Pool);
		register_percentage_command("chlorinator/spa/percentage", Kernel::BodyOfWaterIds::Spa);

		if (!m_Hub->HasCommand("chemistry/controller"))
		{
			// The same object as POST /api/equipment/chemistry/controller.
			m_Hub->RegisterCommand("chemistry/controller",
				[responder, weak_dispatcher](const std::string& /*topic*/, const nlohmann::json& payload)
				{
					const auto dispatcher = weak_dispatcher.lock();
					if (!dispatcher)
					{
						LogWarning(Channel::Mqtt, "Command dispatcher not available for the chemistry controller");
						responder.Respond("chemistry_controller", "error", {{"error", "command dispatcher not available"}});
						return;
					}

					const auto change = Kernel::ChemistryControllerChangeFromJson(payload);
					if (!change.has_value())
					{
						LogWarning(Channel::Mqtt, "Chemistry controller command rejected: a setting is unknown, or the panel does not accept its value");
						responder.Respond("chemistry_controller", STATUS_INVALID_VALUE, nlohmann::json::object());
						return;
					}

					const auto result = dispatcher->ChangeChemistryController(change.value());
					LogDebug(Channel::Mqtt, std::format("Chemistry controller command: {}, result={}", Kernel::Describe(change.value()), std::to_underlying(result)));
					responder.Respond("chemistry_controller", CommandResultToString(result), nlohmann::json::object());
				});
		}

		if (!m_Hub->HasCommand("chlorinator/boost"))
		{
			m_Hub->RegisterCommand("chlorinator/boost",
				[responder, weak_dispatcher](const std::string& /*topic*/, const nlohmann::json& payload)
				{
					LogDebug(Channel::Mqtt, "Received chlorinator boost command");
					try
					{
						auto dispatcher = weak_dispatcher.lock();
						if (!dispatcher)
						{
							LogWarning(Channel::Mqtt, "Command dispatcher not available for chlorinator boost");
							responder.Respond("chlorinator", "error", {{"error", "command dispatcher not available"}});
							return;
						}

						auto action_str = ParsePayloadString(payload);
						if ((action_str != "ON") && (action_str != "OFF"))
						{
							LogWarning(Channel::Mqtt, std::format("Unknown chlorinator boost payload: '{}'", SanitiseForLog(action_str)));
							responder.Respond("chlorinator", STATUS_INVALID_VALUE, {{"action", SanitiseForLog(action_str)}});
							return;
						}
						const bool enable = (action_str == "ON");

						auto result = dispatcher->SetChlorinatorBoost(enable);
						LogDebug(Channel::Mqtt, std::format("Chlorinator boost command: {}, result={}", enable ? "ON" : "OFF", std::to_underlying(result)));
						responder.Respond("chlorinator", CommandResultToString(result), {{"boost", enable}});
					}
					catch (const std::exception& ex)
					{
						LogError(Channel::Mqtt, std::format("Error handling chlorinator boost command: {}", ex.what()));
					}
				});
		}

		// Circulation mode command: accepts "pool", "spa", or "spillover"
		if (!m_Hub->HasCommand("circulation/mode"))
		{
			m_Hub->RegisterCommand("circulation/mode",
				[responder, weak_dispatcher](const std::string& topic, const nlohmann::json& payload)
				{
					LogDebug(Channel::Mqtt, "Received circulation mode command");
					try
					{
						auto dispatcher = weak_dispatcher.lock();
						if (!dispatcher)
						{
							LogWarning(Channel::Mqtt, "Command dispatcher not available for circulation mode");
							responder.Respond("circulation", "error", {{"error", "command dispatcher not available"}});
							return;
						}

						auto mode_str = ParsePayloadString(payload);

						Kernel::CirculationModes mode = Kernel::CirculationModes::Pool;
						if (mode_str == "pool" || mode_str == "Pool")
						{
							mode = Kernel::CirculationModes::Pool;
						}
						else if (mode_str == "spa" || mode_str == "Spa")
						{
							mode = Kernel::CirculationModes::Spa;
						}
						else if (mode_str == "spillover" || mode_str == "Spillover")
						{
							mode = Kernel::CirculationModes::Spillover;
						}
						else
						{
							LogWarning(Channel::Mqtt, std::format("Unknown circulation mode: '{}'", SanitiseForLog(mode_str)));
							responder.Respond("circulation", STATUS_INVALID_VALUE, {{"mode", SanitiseForLog(mode_str)}});
							return;
						}

						auto result = dispatcher->SetCirculationMode(mode);
						LogDebug(Channel::Mqtt, std::format("Circulation mode command: {}, result={}", mode_str, std::to_underlying(result)));
						responder.Respond("circulation", CommandResultToString(result), {{"mode", mode_str}});
					}
					catch (const std::exception& ex)
					{
						LogError(Channel::Mqtt, std::format("Error handling circulation mode command: {}", ex.what()));
					}
				});
		}
	}

	std::shared_ptr<MqttIntegration> CreateMqttIntegration(boost::asio::io_context& io_context, const Options::Mqtt::MqttSettings& settings)
	{
		if (!settings.enabled)
		{
			LogInfo(Channel::Mqtt, "MQTT is disabled, not creating integration");
			return nullptr;
		}

		return std::make_shared<MqttIntegration>(io_context, settings);
	}

}
// namespace AqualinkAutomate::Mqtt
