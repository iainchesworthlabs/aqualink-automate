#pragma once

#include <expected>
#include <string>
#include <vector>

#include <boost/program_options/options_description.hpp>
#include <boost/program_options/variables_map.hpp>

#include "errors/options_errors.h"
#include "options/options_option_type.h"

namespace AqualinkAutomate::Options::Backup
{

	/// One-shot backup and restore commands. All empty (the default) means that the
	/// application starts normally.
	struct tagBackupSettings
	{
		static const std::string& AreaName()
		{
			static const std::string AREA_NAME{ "Backup" };
			return AREA_NAME;
		}

		tagBackupSettings() = default;

		std::string backup_to;
		std::string backup_history_to;
		std::string restore_from;
		std::string restore_history_from;

		/// File whose first line is the passphrase. The AQUALINK_BACKUP_PASSPHRASE
		/// environment variable is the alternative; never a command-line value.
		std::string passphrase_file;

		bool restore_schedules_enabled{ false };
	};
	using BackupSettings = tagBackupSettings;

	class OptionsProcessor
	{
	private:
		AppOptionPtr OPTION_BACKUP_TO{ make_appoption("backup-to", "Write a backup of settings, schedules and preferences to this file, then exit", boost::program_options::value<std::string>()) };
		AppOptionPtr OPTION_BACKUP_HISTORY_TO{ make_appoption("backup-history-to", "Write a copy of the history database to this file, then exit", boost::program_options::value<std::string>()) };
		AppOptionPtr OPTION_RESTORE_FROM{ make_appoption("restore-from", "Restore a backup from this file, then exit. Stop the application first", boost::program_options::value<std::string>()) };
		AppOptionPtr OPTION_RESTORE_HISTORY_FROM{ make_appoption("restore-history-from", "Replace the history database with this copy, then exit. Stop the application first", boost::program_options::value<std::string>()) };
		AppOptionPtr OPTION_PASSPHRASE_FILE{ make_appoption("backup-passphrase-file", "File whose first line encrypts or decrypts the backup (or set AQUALINK_BACKUP_PASSPHRASE). A backup made without a passphrase contains no secrets", boost::program_options::value<std::string>()) };
		AppOptionPtr OPTION_RESTORE_SCHEDULES_ENABLED{ make_appoption("restore-schedules-enabled", "Keep restored schedules enabled if they were enabled in the backup (by default they are restored disabled)", boost::program_options::bool_switch()->default_value(false)) };

		const std::vector<AppOptionPtr> BackupOptionsCollection
		{
			OPTION_BACKUP_TO,
			OPTION_BACKUP_HISTORY_TO,
			OPTION_RESTORE_FROM,
			OPTION_RESTORE_HISTORY_FROM,
			OPTION_PASSPHRASE_FILE,
			OPTION_RESTORE_SCHEDULES_ENABLED
		};

	public:
		using SettingsType = BackupSettings;

	public:
		std::string Name() const { return SettingsType::AreaName(); }
		boost::program_options::options_description Options() const;

		void Validate(const boost::program_options::variables_map& vm) const;
		std::expected<SettingsType, ErrorCodes::Options_ErrorCodes> Process(boost::program_options::variables_map& vm) const;
	};

}
// namespace AqualinkAutomate::Options::Backup
