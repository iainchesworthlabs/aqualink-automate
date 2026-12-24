#pragma once

#include <expected>
#include <optional>

#include <nlohmann/json.hpp>

#include "backup/backup_error.h"
#include "backup/backup_service.h"

namespace AqualinkAutomate::Backup
{

	//=========================================================================
	// A restore requested while the application runs. The running services hold
	// the old state in memory, so the checked backup waits in the authentication
	// directory (owner-only, because it can contain secrets) and is applied at
	// the next start, before any service loads.
	//=========================================================================

	// Check the backup, then keep it for the next start. Replaces an earlier one.
	std::expected<void, BackupError> SavePendingRestore(const nlohmann::json& document, const StatePaths& paths, const RestoreOptions& options);

	// Returns whether there was one to cancel.
	std::expected<bool, BackupError> CancelPendingRestore(const StatePaths& paths);

	// Apply the pending restore, if there is one, and record the result. A restore
	// that fails is discarded, and the application starts with its current state.
	void ApplyPendingRestore(const StatePaths& paths);

	// For the API: a description of the pending restore and the result of the last one
	// applied at startup, or null when there is none.
	nlohmann::json DescribePendingRestore(const StatePaths& paths);
	nlohmann::json DescribeLastRestore(const StatePaths& paths);

	// Name and outcome of each section, as the API reports them.
	nlohmann::json SectionsToJson(const std::vector<SectionReport>& sections);

}
// namespace AqualinkAutomate::Backup
