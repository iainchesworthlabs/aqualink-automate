#include <algorithm>
#include <any>
#include <filesystem>
#include <format>
#include <string>
#include <string_view>
#include <utility>

#include <boost/program_options/errors.hpp>

#include "application/secure_runtime_paths.h"
#include "logging/logging.h"
#include "options/helpers/config_file_helper.h"
#include "options/options_config_file.h"

using namespace AqualinkAutomate::Logging;

namespace AqualinkAutomate::Options
{

	namespace
	{
		namespace fs = std::filesystem;

		constexpr std::string_view SETTINGS_FILE_OPTION{ "settings-file" };

		enum class SavedSettingsUse { Ignore, Apply };

		// --settings-file, from the command line or the configuration file, otherwise
		// settings.conf in the persistent state directory.
		fs::path FindSettingsFile(const boost::program_options::variables_map& vm, const ConfigFileEntries& config_entries)
		{
			if (const auto it = vm.find(std::string{ SETTINGS_FILE_OPTION }); vm.end() != it)
			{
				return it->second.as<std::string>();
			}
			if (const auto it = std::ranges::find(config_entries, SETTINGS_FILE_OPTION, &ConfigFileEntries::value_type::first); config_entries.end() != it)
			{
				return it->second;
			}

			const auto directory = Application::PersistentStateDirectory();
			return directory.empty() ? fs::path{} : directory / "settings.conf";
		}

		// Put the saved settings into `vm`. Returns those that apply: the ones that the
		// command line does not decide.
		SettingsEntries StoreSavedSettings(const SavedSettings& saved, const boost::program_options::options_description& desc, boost::program_options::variables_map& vm)
		{
			SettingsEntries applied{ saved.Entries };
			std::erase_if(applied, [&saved](const auto& entry) { return saved.IsLocked(entry.first); });

			Helper_StoreConfigFileEntries({ applied.begin(), applied.end() }, desc, vm, "Saved settings");
			return applied;
		}

		Result DoParse(State state, SavedSettingsUse use, const std::optional<SettingsEntries>& candidate = std::nullopt)
		{
			auto& [desc, vm, settings, validators] = state;

			SavedSettings saved;
			for (const auto& [name, value] : vm)
			{
				if (!value.defaulted())
				{
					saved.CommandLineOptions.insert(name);
				}
			}

			try
			{
				ConfigFileEntries config_entries;
				if (const auto config = vm.find("config"); vm.end() != config)
				{
					const fs::path config_file{ config->second.as<std::string>() };
					if (!fs::exists(config_file))
					{
						LogError(Channel::Options, std::format("Configuration file not found: {}", config_file.string()));
						return std::unexpected(Error::OptionsParsingFailed);
					}

					LogInfo(Channel::Options, std::format("Loading configuration from: {}", config_file.string()));
					config_entries = Helper_ReadConfigFile(config_file);
				}

				if (SavedSettingsUse::Apply == use)
				{
					saved.File = FindSettingsFile(vm, config_entries);
				}

				if (candidate.has_value())
				{
					saved.Entries = *candidate;
				}
				else if (auto entries = ReadSavedSettings(saved.File); entries.has_value())
				{
					saved.Entries = std::move(*entries);
				}
				else
				{
					LogError(Channel::Options, std::format("The saved settings are not used: {}", entries.error()));
				}

				SettingsEntries applied;
				if (candidate.has_value())
				{
					applied = StoreSavedSettings(saved, *desc, vm);
				}
				else
				{
					try
					{
						// On a copy, so that a bad value does not leave half of the settings applied.
						auto with_saved = vm;
						applied = StoreSavedSettings(saved, *desc, with_saved);
						vm = std::move(with_saved);
					}
					catch (const boost::program_options::error& e)
					{
						// The application must still start, because this file is corrected in its web UI.
						LogError(Channel::Options, std::format("The saved settings in {} are not used: {}", saved.File.string(), e.what()));
					}
				}

				std::erase_if(config_entries, [&applied](const auto& entry)
					{
						return std::ranges::any_of(SavedOptionGroup(entry.first), [&applied](std::string_view name) { return applied.contains(name); });
					});
				Helper_StoreConfigFileEntries(config_entries, *desc, vm, "Config file");
				boost::program_options::notify(vm);

				settings.Set(SavedSettings::AreaName(), std::any{ std::move(saved) });
				return state;
			}
			catch (const boost::program_options::error& e)
			{
				LogError(Channel::Options, std::format("Failed to parse the settings: {}", e.what()));
				return std::unexpected(Error::OptionsParsingFailed);
			}
			catch (const fs::filesystem_error& e)
			{
				LogError(Channel::Options, std::format("Failed to read the settings: {}", e.what()));
				return std::unexpected(Error::OptionsParsingFailed);
			}
		}
	}
	// unnamed namespace

	Transform ParseConfigFile()
	{
		return [](State state) -> Result
			{
				return DoParse(std::move(state), SavedSettingsUse::Ignore);
			};
	}

	Transform ParseSavedSettingsAndConfigFile(std::optional<SettingsEntries> candidate)
	{
		return [candidate = std::move(candidate)](State state) -> Result
			{
				return DoParse(std::move(state), SavedSettingsUse::Apply, candidate);
			};
	}

	Transform Notify()
	{
		return [](State state) -> Result
			{
				auto& [desc, vm, settings, validators] = state;
				boost::program_options::notify(vm);
				return state;
			};
	}

}
// namespace AqualinkAutomate::Options
