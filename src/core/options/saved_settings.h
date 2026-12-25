#pragma once

#include <expected>
#include <filesystem>
#include <map>
#include <set>
#include <span>
#include <string>
#include <string_view>

namespace AqualinkAutomate::Options
{

	// Option long name -> value, as in the configuration file.
	using SettingsEntries = std::map<std::string, std::string, std::less<>>;

	//=========================================================================
	// Settings that the application saves itself, for example from the setup
	// screen (--settings-file). The configuration file stays the user's own: the
	// application never writes it, and a packaged service cannot.
	//
	// Precedence: command line, then saved settings, then configuration file.
	// Options that only make sense together (such as a local and a network serial
	// port) take part as a group: a source that sets one of them replaces the
	// whole group of every source below it.
	//=========================================================================
	struct SavedSettings
	{
		static const std::string& AreaName()
		{
			static const std::string AREA_NAME{ "SavedSettings" };
			return AREA_NAME;
		}

		// Where they are kept. Empty when saving is not possible.
		std::filesystem::path File{};

		SettingsEntries Entries{};

		// Set by the user on the command line, which nothing can override.
		std::set<std::string, std::less<>> CommandLineOptions{};

		// True when the command line decides this option, or another of its group.
		[[nodiscard]] bool IsLocked(std::string_view option) const;
	};

	// The options that belong together with `option`, including itself. Empty when it
	// is not an option that the application may save.
	std::span<const std::string_view> SavedOptionGroup(std::string_view option);

	// A missing file is an empty set of settings.
	std::expected<SettingsEntries, std::string> ReadSavedSettings(const std::filesystem::path& file);

	// The text of the file. Refuses options that may not be saved and values that the file cannot hold.
	std::expected<std::string, std::string> FormatSavedSettings(const SettingsEntries& entries);

	std::expected<void, std::string> WriteSavedSettings(const std::filesystem::path& file, const SettingsEntries& entries);

}
// namespace AqualinkAutomate::Options
