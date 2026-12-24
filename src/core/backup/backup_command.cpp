#include <cstdlib>
#include <format>
#include <fstream>
#include <iostream>
#include <iterator>
#include <string>
#include <system_error>

#include "auth/auth_state_directory.h"
#include "auth/bootstrap.h"
#include "backup/backup_command.h"
#include "options/options_app_options.h"
#include "options/options_auth_options.h"
#include "options/options_backup_options.h"
#include "options/options_equipment_options.h"
#include "options/options_history_options.h"
#include "options/options_preferences_options.h"
#include "options/options_scheduling_options.h"
#include "options/saved_settings.h"
#include "utility/atomic_file.h"

namespace AqualinkAutomate::Backup
{

	namespace
	{
		// The answer to a direct command belongs on the terminal, not only in the log.
		int Failed(std::string_view what, const BackupError& error)
		{
			std::cerr << what << " failed: " << error.Message << ".\n";
			return EXIT_FAILURE;
		}

		std::string_view Describe(SectionOutcome outcome)
		{
			switch (outcome)
			{
				using enum SectionOutcome;

			case Done:            return "included";
			case NotConfigured:   return "not included: not configured on this installation";
			case NotPresent:      return "not included: no data";
			case NeedsPassphrase: return "not included: secret; set a passphrase to include it";
			}
			return "unknown";
		}

		void PrintSections(const std::vector<SectionReport>& sections)
		{
			for (const auto& section : sections)
			{
				std::cout << "  " << section.Name << ": " << Describe(section.Outcome) << '\n';
			}
		}

		std::expected<std::optional<std::string>, BackupError> ReadPassphrase(const std::string& passphrase_file)
		{
			std::string passphrase;

			if (!passphrase_file.empty())
			{
				std::ifstream in(passphrase_file);
				if (!in.is_open() || !std::getline(in, passphrase))
				{
					return std::unexpected(BackupError{ "backup_passphrase_unreadable", std::format("the passphrase file {} cannot be read", passphrase_file) });
				}
				if (!passphrase.empty() && ('\r' == passphrase.back()))
				{
					passphrase.pop_back();
				}
			}
			else if (const char* from_environment = std::getenv("AQUALINK_BACKUP_PASSPHRASE"); nullptr != from_environment)
			{
				passphrase = from_environment;
			}
			else
			{
				return std::optional<std::string>{};
			}

			return std::optional{ std::move(passphrase) };
		}

		int CreateBackupFile(const Options::Backup::BackupSettings& request, const StatePaths& paths)
		{
			const auto passphrase = ReadPassphrase(request.passphrase_file);
			if (!passphrase.has_value())
			{
				return Failed("Backup", passphrase.error());
			}
			if (passphrase->has_value())
			{
				if (const auto problem = Auth::ValidatePasswordPolicy(**passphrase); problem.has_value())
				{
					return Failed("Backup", { "backup_passphrase_weak", "the passphrase must have at least 12 characters" });
				}
			}

			const auto contents = CreateBackup(paths, passphrase->has_value());
			if (!contents.has_value())
			{
				return Failed("Backup", contents.error());
			}

			const auto text = SerialiseBackup(contents->Document, *passphrase);
			if (!text.has_value())
			{
				return Failed("Backup", text.error());
			}
			if (const auto written = Utility::WriteFileAtomically(request.backup_to, *text, Utility::FileAccess::OwnerOnly); !written.has_value())
			{
				return Failed("Backup", { "backup_write_failed", written.error() });
			}

			std::cout << "Backup written to " << request.backup_to << (passphrase->has_value() ? " (encrypted)" : " (no secrets)") << ".\n";
			PrintSections(contents->Sections);
			return EXIT_SUCCESS;
		}

		int RestoreBackupFile(const Options::Backup::BackupSettings& request, const Options::Settings& settings, StatePaths paths)
		{
			const auto passphrase = ReadPassphrase(request.passphrase_file);
			if (!passphrase.has_value())
			{
				return Failed("Restore", passphrase.error());
			}

			std::error_code size_ec;
			const auto size = std::filesystem::file_size(request.restore_from, size_ec);
			if (size_ec)
			{
				return Failed("Restore", { "backup_invalid", std::format("{} cannot be read: {}", request.restore_from, size_ec.message()) });
			}
			if (size > MAX_BACKUP_BYTES)
			{
				return Failed("Restore", { "backup_invalid", "the file is too large to be a backup" });
			}

			std::ifstream in(request.restore_from, std::ios::binary);
			const std::string text{ std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>() };

			const auto document = ParseBackup(text, *passphrase);
			if (!document.has_value())
			{
				return Failed("Restore", document.error());
			}

			if (paths.AuthDirectory.empty() && (*document)["sections"].contains("users"))
			{
				// A new installation has no authentication directory yet.
				if (const auto auth_settings = settings.Get<Options::Auth::AuthSettings>(); auth_settings.has_value())
				{
					paths.AuthDirectory = Auth::PrepareAuthStateDirectory(auth_settings->get().auth_state_dir);
				}
			}

			const auto result = RestoreBackup(*document, paths, { .KeepSchedulesEnabled = request.restore_schedules_enabled });
			if (!result.has_value())
			{
				return Failed("Restore", result.error());
			}

			std::cout << "Restored " << request.restore_from << ".\n";
			PrintSections(result->Sections);
			std::cout << "The previous files are in " << result->PreviousState.string() << ".\n";
			if (!result->ConfigurationCopy.empty())
			{
				std::cout << "The configuration in use was not changed. The configuration from the backup is in " << result->ConfigurationCopy.string() << ".\n";
			}
			if (!request.restore_schedules_enabled && (*document)["sections"].contains("schedules"))
			{
				std::cout << "Restored schedules are disabled. Check them, then enable them on the Schedules page.\n";
			}
			return EXIT_SUCCESS;
		}
	}
	// unnamed namespace

	StatePaths StatePathsFromSettings(const Options::Settings& settings)
	{
		StatePaths paths;

		if (const auto app = settings.Get<Options::App::AppSettings>(); app.has_value()) { paths.ConfigFile = app->get().config_file; }
		if (const auto saved = settings.Get<Options::SavedSettings>(); saved.has_value()) { paths.SettingsFile = saved->get().File; }
		if (const auto scheduling = settings.Get<Options::Scheduling::SchedulingSettings>(); scheduling.has_value()) { paths.SchedulesFile = scheduling->get().schedules_file; }
		if (const auto preferences = settings.Get<Options::Preferences::PreferencesSettings>(); preferences.has_value()) { paths.PreferencesFile = preferences->get().preferences_file; }
		if (const auto equipment = settings.Get<Options::Equipment::EquipmentSettings>(); equipment.has_value()) { paths.EquipmentCacheFile = equipment->get().equipment_cache_file; }
		if (const auto history = settings.Get<Options::History::HistorySettings>(); history.has_value()) { paths.HistoryDatabase = history->get().db_path; }
		if (const auto auth = settings.Get<Options::Auth::AuthSettings>(); auth.has_value()) { paths.AuthDirectory = Auth::FindAuthStateDirectory(auth->get().auth_state_dir); }

		return paths;
	}

	std::optional<int> RunRequestedCommand(const Options::Settings& settings)
	{
		const auto request_result = settings.Get<Options::Backup::BackupSettings>();
		if (!request_result.has_value())
		{
			return std::nullopt;
		}

		const auto& request = request_result->get();
		const auto paths = StatePathsFromSettings(settings);
		std::optional<int> exit_code;

		if (!request.backup_to.empty())
		{
			exit_code = CreateBackupFile(request, paths);
		}
		if (!request.restore_from.empty())
		{
			exit_code = RestoreBackupFile(request, settings, paths);
		}
		if (exit_code.has_value() && (EXIT_SUCCESS != *exit_code))
		{
			return exit_code;
		}

		if (!request.backup_history_to.empty())
		{
			const auto copied = BackUpHistory(paths, request.backup_history_to);
			if (!copied.has_value())
			{
				return Failed("History backup", copied.error());
			}
			std::cout << "History written to " << request.backup_history_to << ".\n";
			exit_code = EXIT_SUCCESS;
		}
		if (!request.restore_history_from.empty())
		{
			const auto restored = RestoreHistory(request.restore_history_from, paths);
			if (!restored.has_value())
			{
				return Failed("History restore", restored.error());
			}
			std::cout << "History restored from " << request.restore_history_from << ". The previous database has the suffix .before-restore.\n";
			exit_code = EXIT_SUCCESS;
		}

		return exit_code;
	}

}
// namespace AqualinkAutomate::Backup
