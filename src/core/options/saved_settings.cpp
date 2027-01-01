#include <algorithm>
#include <array>
#include <format>
#include <system_error>
#include <utility>

#include "logging/logging.h"
#include "options/helpers/config_file_helper.h"
#include "options/saved_settings.h"
#include "utility/atomic_file.h"

using namespace AqualinkAutomate::Logging;

namespace AqualinkAutomate::Options
{

	namespace
	{
		namespace fs = std::filesystem;
		using std::string_view_literals::operator""sv;

		constexpr std::array CONNECTION_GROUP{ "serial-port"sv, "remote-serial-port"sv, "baudrate"sv, "rfc2217"sv, "no-rfc2217"sv, "rawtcp"sv };
		constexpr std::array EMULATION_GROUP{ "jandy-disable-emulation"sv, "jandy-device-type"sv, "jandy-device-id"sv, "jandy-auto-startup"sv };
		// One group, so that a saved broker never receives the password of another one.
		constexpr std::array MQTT_GROUP{ "mqtt"sv, "mqtt-host"sv, "mqtt-port"sv, "mqtt-username"sv, "mqtt-password"sv, "mqtt-tls"sv, "home-assistant"sv };
		constexpr std::array MATTER_GROUP{ "matter"sv };
		constexpr std::array HISTORY_GROUP{ "history-db"sv };
		constexpr std::array SCHEDULES_GROUP{ "schedules-file"sv };

		// One group, because the other features need the fast touch panel.
		constexpr std::array TOUCH_PANEL_GROUP{ "jandy-fast-touch-panel"sv, "jandy-one-message-setpoints"sv, "jandy-one-message-switching"sv, "jandy-change-notices"sv, "jandy-one-message-lights"sv };
		constexpr std::array PANEL_CLOCK_GROUP{ "jandy-correct-panel-clock"sv };
		constexpr std::array SPA_LINK_GROUP{ "jandy-spa-link-editing"sv };
		constexpr std::array LAMINAR_GROUP{ "jandy-laminar-pattern"sv };
		constexpr std::array CHEMLINK_GROUP{ "jandy-chemlink-editing"sv };
		constexpr std::array SET_POINT_GROUP{ "jandy-set-point-editing"sv };

		constexpr std::array<std::span<const std::string_view>, 12> SAVED_OPTION_GROUPS{ CONNECTION_GROUP, EMULATION_GROUP, MQTT_GROUP, MATTER_GROUP, HISTORY_GROUP, SCHEDULES_GROUP, TOUCH_PANEL_GROUP, PANEL_CLOCK_GROUP, SPA_LINK_GROUP, LAMINAR_GROUP, CHEMLINK_GROUP, SET_POINT_GROUP };

		bool IsSingleLine(std::string_view value)
		{
			constexpr std::string_view BLANKS{ " \t\r\n" };
			return value.empty() || ((std::string_view::npos == value.find_first_of("\r\n"))
				&& (std::string_view::npos == BLANKS.find(value.front())) && (std::string_view::npos == BLANKS.find(value.back())));
		}
	}
	// unnamed namespace

	bool SavedSettings::IsLocked(std::string_view option) const
	{
		return std::ranges::any_of(SavedOptionGroup(option), [this](std::string_view name) { return CommandLineOptions.contains(name); });
	}

	std::span<const std::string_view> SavedOptionGroup(std::string_view option)
	{
		const auto it = std::ranges::find_if(SAVED_OPTION_GROUPS, [option](const auto& group) { return std::ranges::find(group, option) != group.end(); });
		return (SAVED_OPTION_GROUPS.end() == it) ? std::span<const std::string_view>{} : *it;
	}

	std::expected<SettingsEntries, std::string> ReadSavedSettings(const fs::path& file)
	{
		std::error_code ec;
		if (file.empty() || !fs::exists(file, ec))
		{
			return SettingsEntries{};
		}
		if (!fs::is_regular_file(file, ec))
		{
			return std::unexpected(std::format("{} is not a file", file.string()));
		}

		SettingsEntries entries;
		for (auto& [name, value] : Helper_ReadConfigFile(file))
		{
			if (SavedOptionGroup(name).empty())
			{
				LogWarning(Channel::Options, std::format("{}: '{}' cannot be a saved setting; set it in the configuration file", file.string(), name));
				continue;
			}
			entries.insert_or_assign(std::move(name), std::move(value));
		}
		return entries;
	}

	std::expected<std::string, std::string> FormatSavedSettings(const SettingsEntries& entries)
	{
		std::string text{ "# Saved by Aqualink Automate. Change these settings in the web UI.\n" };
		for (const auto& [name, value] : entries)
		{
			if (SavedOptionGroup(name).empty())
			{
				return std::unexpected(std::format("'{}' cannot be a saved setting", name));
			}
			if (!IsSingleLine(value))
			{
				return std::unexpected(std::format("the value of '{}' has a line break, or a space at its start or end", name));
			}
			text += std::format("{} = {}\n", name, value);
		}

		return text;
	}

	std::expected<void, std::string> WriteSavedSettings(const fs::path& file, const SettingsEntries& entries)
	{
		if (file.empty())
		{
			return std::unexpected(std::string{ "there is no file for saved settings (--settings-file)" });
		}

		return FormatSavedSettings(entries).and_then([&file](const std::string& text)
			{
				std::error_code ignored;
				fs::create_directories(file.parent_path(), ignored);

				// It can contain the password of the MQTT broker.
				return Utility::WriteFileAtomically(file, text, Utility::FileAccess::OwnerOnly);
			});
	}

}
// namespace AqualinkAutomate::Options
