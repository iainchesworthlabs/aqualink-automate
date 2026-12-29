#pragma once

#include <cstdint>
#include <expected>
#include <filesystem>
#include <set>
#include <string>
#include <string_view>

#include <nlohmann/json.hpp>

#include "options/options_settings.h"
#include "options/saved_settings.h"
#include "setup/listen_test.h"

namespace AqualinkAutomate::Setup
{

	// The settings that the setup screen shows and changes.
	struct SetupSettings
	{
		ConnectionSettings Connection{};

		// Emulation is what lets the application send on the controller's bus.
		bool EmulationEnabled{ false };

		struct Mqtt
		{
			bool Enabled{ false };
			std::string Host{};
			std::uint16_t Port{ 1883 };
			std::string Username{};
			std::string Password{};
			bool UseTls{ false };
			bool HomeAssistant{ false };
		};
		Mqtt Broker{};

		// Only the container image has the Matter bridge, and its entrypoint starts it.
		bool MatterEnabled{ true };

		std::string HistoryDatabase{};   // Empty: off.
		std::string SchedulesFile{};     // Empty: off.
	};

	// Everything except EmulationEnabled, which belongs to the controller's own options.
	SetupSettings SetupSettingsFrom(const Options::Settings& settings);

	// Never contains the broker password, only whether there is one.
	nlohmann::json ToJson(const SetupSettings& settings);

	// The groups of a setup request that the command line decides, by their JSON name.
	std::set<std::string, std::less<>> LockedGroups(const Options::SavedSettings& saved);

	struct SetupError
	{
		std::string Code;
		std::string Message;
	};

	// The connection of a request: { "type": "local", "serial_port" } or
	// { "type": "network", "remote_serial_port", "transport": "rfc2217" | "raw" }.
	std::expected<ConnectionSettings, SetupError> ConnectionFromJson(const nlohmann::json& connection);

	// The saved settings with the changes of a request. `body` has the shape of ToJson();
	// a group that is not in it stays the same. Files that a request turns on go in
	// `state_directory`: a client cannot choose a path.
	std::expected<Options::SettingsEntries, SetupError> ApplySetupRequest(const nlohmann::json& body, const Options::SavedSettings& saved, const SetupSettings& current, const std::filesystem::path& state_directory);

}
// namespace AqualinkAutomate::Setup
