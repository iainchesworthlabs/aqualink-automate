#pragma once

#include <optional>

#include "options/options_registry.h"
#include "options/saved_settings.h"

namespace AqualinkAutomate::Options
{

	/// Pipeline transform: if --config was provided on the CLI, reads the
	/// INI-style configuration file and stores its values into the variables_map.
	/// CLI values take precedence (first-write-wins via boost::program_options::store).
	/// Always calls notify(vm) at the end.
	[[nodiscard]] Transform ParseConfigFile();

	/// Pipeline transform: apply the saved settings, then the configuration file, below
	/// the command line, and add a SavedSettings area. With a `candidate`, use it in
	/// place of the file: this checks settings before they are saved.
	[[nodiscard]] Transform ParseSavedSettingsAndConfigFile(std::optional<SettingsEntries> candidate = std::nullopt);

	/// Standalone notify transform for pipelines that don't use ParseConfigFile()
	/// (e.g. unit tests). Calls boost::program_options::notify(vm).
	[[nodiscard]] Transform Notify();

}
// namespace AqualinkAutomate::Options
