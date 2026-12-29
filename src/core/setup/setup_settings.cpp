#include <array>
#include <format>
#include <limits>
#include <optional>
#include <utility>

#include "options/options_history_options.h"
#include "options/options_matter_options.h"
#include "options/options_mqtt_options.h"
#include "options/options_scheduling_options.h"
#include "options/options_serial_options.h"
#include "setup/setup_settings.h"

namespace AqualinkAutomate::Setup
{

	namespace
	{
		using Entries = Options::SettingsEntries;

		// JSON name of a group -> one option of it, which finds the others.
		constexpr std::array<std::pair<std::string_view, std::string_view>, 6> GROUPS
		{ {
			{ "connection", "serial-port" },
			{ "emulation", "jandy-disable-emulation" },
			{ "mqtt", "mqtt" },
			{ "matter", "matter" },
			{ "history", "history-db" },
			{ "schedules", "schedules-file" }
		} };

		constexpr std::string_view HISTORY_FILE_NAME{ "history.db" };
		constexpr std::string_view SCHEDULES_FILE_NAME{ "schedules.json" };

		std::unexpected<SetupError> Invalid(std::string message)
		{
			return std::unexpected(SetupError{ "invalid_request", std::move(message) });
		}

		std::optional<std::string> TextFrom(const nlohmann::json& object, const char* name)
		{
			const auto it = object.find(name);
			return ((object.end() != it) && it->is_string()) ? std::optional{ it->get<std::string>() } : std::nullopt;
		}

		std::optional<bool> FlagFrom(const nlohmann::json& object, const char* name)
		{
			const auto it = object.find(name);
			return ((object.end() != it) && it->is_boolean()) ? std::optional{ it->get<bool>() } : std::nullopt;
		}

		Entries ConnectionEntries(const ConnectionSettings& connection)
		{
			if (connection.RemoteSerialPort.empty())
			{
				return { { "serial-port", connection.SerialPort } };
			}
			return { { "remote-serial-port", connection.RemoteSerialPort }, { "rawtcp", connection.Rfc2217 ? "false" : "true" } };
		}

		std::expected<Entries, SetupError> MqttEntries(const nlohmann::json& mqtt, const SetupSettings::Mqtt& current)
		{
			const auto enabled = FlagFrom(mqtt, "enabled");
			if (!enabled.has_value())
			{
				return Invalid("'mqtt.enabled' must be true or false");
			}
			if (!*enabled)
			{
				return Entries{ { "mqtt", "false" } };
			}

			const auto host = TextFrom(mqtt, "host");
			const auto port = mqtt.value("port", nlohmann::json(1883));
			const auto username = mqtt.contains("username") ? TextFrom(mqtt, "username") : std::string{};
			const auto tls = mqtt.contains("tls") ? FlagFrom(mqtt, "tls") : false;
			const auto home_assistant = mqtt.contains("home_assistant") ? FlagFrom(mqtt, "home_assistant") : false;

			if (!host.has_value() || host->empty() || !username.has_value() || !tls.has_value() || !home_assistant.has_value())
			{
				return Invalid("'mqtt' needs a 'host', and 'username', 'tls' and 'home_assistant' must have the correct type");
			}
			if (!port.is_number_integer() || (1 > port.get<std::int64_t>()) || (std::numeric_limits<std::uint16_t>::max() < port.get<std::int64_t>()))
			{
				return Invalid("'mqtt.port' must be a number from 1 to 65535");
			}

			std::string password;
			if (mqtt.contains("password") && !mqtt["password"].is_null())
			{
				if (!mqtt["password"].is_string())
				{
					return Invalid("'mqtt.password' must be a string");
				}
				password = mqtt["password"].get<std::string>();
			}
			else if (*host == current.Host)
			{
				// Kept only for the same broker, so that a changed host cannot collect it.
				password = current.Password;
			}

			Entries entries
			{
				{ "mqtt", "true" },
				{ "mqtt-host", *host },
				{ "mqtt-port", std::to_string(port.get<std::int64_t>()) },
				{ "mqtt-tls", *tls ? "true" : "false" },
				{ "home-assistant", *home_assistant ? "true" : "false" }
			};
			if (!username->empty()) { entries.emplace("mqtt-username", *username); }
			if (!password.empty()) { entries.emplace("mqtt-password", std::move(password)); }
			return entries;
		}

		// A group with only an on/off switch for a file.
		std::expected<Entries, SetupError> FileEntries(const nlohmann::json& group, std::string_view option, const std::string& current, const std::filesystem::path& default_file)
		{
			const auto enabled = FlagFrom(group, "enabled");
			if (!enabled.has_value())
			{
				return Invalid(std::format("the switch for '{}' must be {{ \"enabled\": true or false }}", option));
			}
			return Entries{ { std::string{ option }, !*enabled ? std::string{} : (current.empty() ? default_file.string() : current) } };
		}

		std::expected<Entries, SetupError> GroupEntries(std::string_view name, const nlohmann::json& group, const SetupSettings& current, const std::filesystem::path& state_directory)
		{
			if (!group.is_object())
			{
				return Invalid(std::format("'{}' must be an object", name));
			}
			if ("connection" == name)
			{
				return ConnectionFromJson(group).transform(ConnectionEntries);
			}
			if ("emulation" == name)
			{
				const auto enabled = FlagFrom(group, "enabled");
				if (!enabled.has_value())
				{
					return Invalid("'emulation.enabled' must be true or false");
				}
				// Automatic, because the choice of a free address needs a look at the bus.
				return *enabled ? Entries{ { "jandy-auto-startup", "true" } } : Entries{ { "jandy-disable-emulation", "true" } };
			}
			if ("mqtt" == name)
			{
				return MqttEntries(group, current.Broker);
			}
			if ("matter" == name)
			{
				const auto enabled = FlagFrom(group, "enabled");
				if (!enabled.has_value())
				{
					return Invalid("'matter.enabled' must be true or false");
				}
				return Entries{ { "matter", *enabled ? "true" : "false" } };
			}
			if ("history" == name)
			{
				return FileEntries(group, "history-db", current.HistoryDatabase, state_directory / HISTORY_FILE_NAME);
			}
			return FileEntries(group, "schedules-file", current.SchedulesFile, state_directory / SCHEDULES_FILE_NAME);
		}
	}
	// unnamed namespace

	SetupSettings SetupSettingsFrom(const Options::Settings& settings)
	{
		SetupSettings result;

		if (const auto serial = settings.Get<Options::Serial::SerialSettings>(); serial.has_value())
		{
			const auto& values = serial->get();
			result.Connection = { .SerialPort = values.serial_port, .RemoteSerialPort = values.remote_serial_port, .Rfc2217 = values.use_rfc2217 && !values.use_rawtcp };
		}
		if (const auto mqtt = settings.Get<Options::Mqtt::MqttSettings>(); mqtt.has_value())
		{
			const auto& values = mqtt->get();
			result.Broker =
			{
				.Enabled = values.enabled,
				.Host = values.broker_host,
				.Port = values.broker_port,
				.Username = values.username,
				.Password = values.password,
				.UseTls = values.tls.use_tls,
				.HomeAssistant = values.home_assistant_enabled
			};
		}
		if (const auto matter = settings.Get<Options::Matter::MatterSettings>(); matter.has_value())
		{
			result.MatterEnabled = matter->get().enabled;
		}
		if (const auto history = settings.Get<Options::History::HistorySettings>(); history.has_value())
		{
			result.HistoryDatabase = history->get().db_path;
		}
		if (const auto schedules = settings.Get<Options::Scheduling::SchedulingSettings>(); schedules.has_value())
		{
			result.SchedulesFile = schedules->get().schedules_file;
		}
		return result;
	}

	nlohmann::json ToJson(const SetupSettings& settings)
	{
		const auto& [serial_port, remote_serial_port, rfc2217] = settings.Connection;
		return
		{
			{ "connection", remote_serial_port.empty()
				? nlohmann::json{ { "type", "local" }, { "serial_port", serial_port } }
				: nlohmann::json{ { "type", "network" }, { "remote_serial_port", remote_serial_port }, { "transport", rfc2217 ? "rfc2217" : "raw" } } },
			{ "emulation", { { "enabled", settings.EmulationEnabled } } },
			{ "mqtt",
				{
					{ "enabled", settings.Broker.Enabled },
					{ "host", settings.Broker.Host },
					{ "port", settings.Broker.Port },
					{ "username", settings.Broker.Username },
					{ "password_set", !settings.Broker.Password.empty() },
					{ "tls", settings.Broker.UseTls },
					{ "home_assistant", settings.Broker.HomeAssistant }
				} },
			{ "matter", { { "enabled", settings.MatterEnabled } } },
			{ "history", { { "enabled", !settings.HistoryDatabase.empty() } } },
			{ "schedules", { { "enabled", !settings.SchedulesFile.empty() } } }
		};
	}

	std::set<std::string, std::less<>> LockedGroups(const Options::SavedSettings& saved)
	{
		std::set<std::string, std::less<>> locked;
		for (const auto& [name, option] : GROUPS)
		{
			if (saved.IsLocked(option))
			{
				locked.emplace(name);
			}
		}
		return locked;
	}

	std::expected<ConnectionSettings, SetupError> ConnectionFromJson(const nlohmann::json& connection)
	{
		const auto type = connection.is_object() ? TextFrom(connection, "type") : std::nullopt;
		if ("local" == type)
		{
			const auto port = TextFrom(connection, "serial_port");
			if (port.has_value() && !port->empty())
			{
				return ConnectionSettings{ .SerialPort = *port };
			}
			return Invalid("a local connection needs a 'serial_port'");
		}
		if ("network" == type)
		{
			const auto port = TextFrom(connection, "remote_serial_port");
			const auto transport = connection.contains("transport") ? TextFrom(connection, "transport") : "rfc2217";
			if (port.has_value() && !port->empty() && (("rfc2217" == transport) || ("raw" == transport)))
			{
				return ConnectionSettings{ .RemoteSerialPort = *port, .Rfc2217 = ("rfc2217" == transport) };
			}
			return Invalid("a network connection needs a 'remote_serial_port' (host:port), and a 'transport' that is 'rfc2217' or 'raw'");
		}
		return Invalid("'connection.type' must be 'local' or 'network'");
	}

	std::expected<Options::SettingsEntries, SetupError> ApplySetupRequest(const nlohmann::json& body, const Options::SavedSettings& saved, const SetupSettings& current, const std::filesystem::path& state_directory)
	{
		if (!body.is_object())
		{
			return Invalid("expected a JSON object");
		}

		Entries result{ saved.Entries };
		bool changed{ false };

		for (const auto& [name, option] : GROUPS)
		{
			const auto group = body.find(name);
			if (body.end() == group)
			{
				continue;
			}
			if (saved.IsLocked(option))
			{
				return std::unexpected(SetupError{ "setting_locked", std::format("'{}' is set on the command line and cannot be changed here", name) });
			}

			auto entries = GroupEntries(name, *group, current, state_directory);
			if (!entries.has_value())
			{
				return std::unexpected(entries.error());
			}

			for (const auto& member : Options::SavedOptionGroup(option))
			{
				result.erase(std::string{ member });
			}
			result.merge(*entries);
			changed = true;
		}

		if (!changed)
		{
			return Invalid("the request has no settings");
		}

		// A new connection can lead to another controller, and emulation is on when no
		// option says otherwise. So the person must decide about both together.
		if (body.contains("connection") && !body.contains("emulation") && !saved.IsLocked("jandy-disable-emulation"))
		{
			return Invalid("a change of 'connection' also needs 'emulation'");
		}
		return result;
	}

}
// namespace AqualinkAutomate::Setup
