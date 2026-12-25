#pragma once

#include <cstddef>
#include <expected>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include <nlohmann/json.hpp>

#include "backup/backup_error.h"

namespace AqualinkAutomate::Backup
{

	// Where this installation keeps its state. An empty path means that the feature
	// is not configured.
	struct StatePaths
	{
		std::filesystem::path ConfigFile{};
		std::filesystem::path SettingsFile{};
		std::filesystem::path SchedulesFile{};
		std::filesystem::path PreferencesFile{};
		std::filesystem::path EquipmentCacheFile{};
		std::filesystem::path AuthDirectory{};
		std::filesystem::path HistoryDatabase{};
	};

	enum class SectionOutcome
	{
		Done,            // Copied to the backup, or restored from it.
		NotConfigured,   // This installation has no location for it.
		NotPresent,      // There is nothing to copy.
		NeedsPassphrase  // It is a secret and the backup is not encrypted.
	};

	// Stable text for the API ("done", "not_configured", ...).
	std::string_view ToString(SectionOutcome outcome);

	struct SectionReport
	{
		std::string Name;
		SectionOutcome Outcome{ SectionOutcome::Done };
	};

	struct BackupContents
	{
		nlohmann::json Document;
		std::vector<SectionReport> Sections;
	};

	struct RestoreOptions
	{
		// Restored schedules operate real equipment, so they arrive disabled unless
		// the caller asks for them to keep their saved state.
		bool KeepSchedulesEnabled{ false };
	};

	struct RestoreResult
	{
		std::vector<SectionReport> Sections;
		std::filesystem::path PreviousState{};           // Copies of the files that were replaced.
		std::filesystem::path ConfigurationCopy{};       // The configuration from the backup, for reference.
	};

	inline constexpr std::string_view BACKUP_FORMAT{ "aqualink-automate-backup" };
	inline constexpr unsigned int BACKUP_FORMAT_VERSION{ 1 };
	inline constexpr std::size_t MAX_BACKUP_BYTES{ 16 * 1024 * 1024 };

	//=========================================================================
	// Backup and restore of the installation's state files (not its history
	// database, which has its own functions below).
	//
	// Everything works on files, never on running services. Creating a backup is
	// safe at any time, because each file is replaced atomically. Restoring is
	// only safe while no service holds the old contents in memory: before the
	// services load at startup, or with the application stopped.
	//=========================================================================

	// Fails rather than leaving out a file that exists but cannot be read.
	std::expected<BackupContents, BackupError> CreateBackup(const StatePaths& paths, bool include_secrets);

	// Text form of a backup. With a passphrase the contents are encrypted.
	std::expected<std::string, BackupError> SerialiseBackup(const nlohmann::json& document, const std::optional<std::string>& passphrase);

	// Inverse of SerialiseBackup. Checks the format, the version and the passphrase.
	std::expected<nlohmann::json, BackupError> ParseBackup(std::string_view text, const std::optional<std::string>& passphrase);

	// As ParseBackup, for a backup file that is already parsed as JSON.
	std::expected<nlohmann::json, BackupError> OpenBackup(nlohmann::json document, const std::optional<std::string>& passphrase);

	// Every check that RestoreBackup makes, without replacing anything. Returns what
	// a restore would do with each section.
	std::expected<std::vector<SectionReport>, BackupError> CheckRestore(const nlohmann::json& document, const StatePaths& paths, const RestoreOptions& options);

	// Check every section, keep copies of the current files, then replace them. On
	// any error the installation is left as it was.
	std::expected<RestoreResult, BackupError> RestoreBackup(const nlohmann::json& document, const StatePaths& paths, const RestoreOptions& options);

	// Copy the history database to `target` as one consistent file. Safe while the
	// application is running.
	std::expected<void, BackupError> BackUpHistory(const StatePaths& paths, const std::filesystem::path& target);

	// Replace the history database. The previous one is kept with the suffix
	// ".before-restore".
	std::expected<void, BackupError> RestoreHistory(const std::filesystem::path& source, const StatePaths& paths);

	// The folder for files that restore creates: next to the installation's own
	// state, so that it is on the same persistent storage. Empty when no state is
	// configured.
	std::filesystem::path StateDirectory(const StatePaths& paths);

}
// namespace AqualinkAutomate::Backup
