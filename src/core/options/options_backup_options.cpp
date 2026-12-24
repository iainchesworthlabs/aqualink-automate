#include "options/helpers/build_options_description.h"
#include "options/helpers/conflicting_options_helper.h"
#include "options/options_backup_options.h"

namespace AqualinkAutomate::Options::Backup
{

	boost::program_options::options_description OptionsProcessor::Options() const
	{
		return BuildOptionsDescription(SettingsType::AreaName(), BackupOptionsCollection);
	}

	void OptionsProcessor::Validate(const boost::program_options::variables_map& vm) const
	{
		// One run either saves or replaces the state, never both.
		for (const auto& backup : { OPTION_BACKUP_TO, OPTION_BACKUP_HISTORY_TO })
		{
			for (const auto& restore : { OPTION_RESTORE_FROM, OPTION_RESTORE_HISTORY_FROM })
			{
				Helper_CheckForConflictingOptions(vm, backup, restore);
			}
		}
	}

	std::expected<OptionsProcessor::SettingsType, ErrorCodes::Options_ErrorCodes> OptionsProcessor::Process(boost::program_options::variables_map& vm) const
	{
		SettingsType settings;

		const auto read_path = [&vm](const AppOptionPtr& option, std::string& target)
		{
			if (option->IsPresent(vm))
			{
				target = option->As<std::string>(vm);
			}
		};

		read_path(OPTION_BACKUP_TO, settings.backup_to);
		read_path(OPTION_BACKUP_HISTORY_TO, settings.backup_history_to);
		read_path(OPTION_RESTORE_FROM, settings.restore_from);
		read_path(OPTION_RESTORE_HISTORY_FROM, settings.restore_history_from);
		read_path(OPTION_PASSPHRASE_FILE, settings.passphrase_file);

		if (OPTION_RESTORE_SCHEDULES_ENABLED->IsPresent(vm))
		{
			settings.restore_schedules_enabled = OPTION_RESTORE_SCHEDULES_ENABLED->As<bool>(vm);
		}

		return settings;
	}

}
// namespace AqualinkAutomate::Options::Backup
