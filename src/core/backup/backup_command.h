#pragma once

#include <optional>

#include "backup/backup_service.h"
#include "options/options_settings.h"

namespace AqualinkAutomate::Backup
{

	// The state files that the effective settings select.
	StatePaths StatePathsFromSettings(const Options::Settings& settings);

	// Run the backup or restore requested on the command line (--backup-to and
	// related options). Returns the process exit code, or nullopt when nothing was
	// requested and the application must start normally.
	std::optional<int> RunRequestedCommand(const Options::Settings& settings);

}
// namespace AqualinkAutomate::Backup
