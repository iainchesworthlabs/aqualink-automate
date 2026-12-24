#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <sstream>
#include <string>

#include <boost/test/unit_test.hpp>

#include "backup/backup_command.h"
#include "options/options_backup_options.h"
#include "options/options_history_options.h"
#include "options/options_preferences_options.h"
#include "options/options_scheduling_options.h"
#include "options/options_settings.h"

using namespace AqualinkAutomate;
namespace fs = std::filesystem;

namespace
{
	struct CommandFixture
	{
		fs::path Root{ fs::temp_directory_path() / "aqualink_backup_command_tests" };
		Options::Backup::BackupSettings Request;
		std::ostringstream Output;
		std::streambuf* PreviousOut{ std::cout.rdbuf(Output.rdbuf()) };
		std::streambuf* PreviousErr{ std::cerr.rdbuf(Output.rdbuf()) };

		CommandFixture()
		{
			fs::remove_all(Root);
			fs::create_directories(Root);
			Write("passphrase", "correct horse battery\r\nsecond line\n");
			Write("schedules.json", R"([{ "uuid": "s1", "name": "Morning", "enabled": true, "days_of_week": 1, "time_local": "06:30", "action": { "type": "pool_setpoint", "value": 80 } }])");
		}

		~CommandFixture()
		{
			std::cout.rdbuf(PreviousOut);
			std::cerr.rdbuf(PreviousErr);
			std::error_code ignored;
			fs::remove_all(Root, ignored);
		}

		void Write(const std::string& name, const std::string& contents) const
		{
			std::ofstream(Root / name, std::ios::binary) << contents;
		}

		std::string Read(const std::string& name) const
		{
			std::ifstream in(Root / name, std::ios::binary);
			return { std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>() };
		}

		std::string PathOf(const std::string& name) const { return (Root / name).string(); }

		std::optional<int> Run() const
		{
			Options::Settings settings;
			Options::Scheduling::SchedulingSettings scheduling;
			scheduling.schedules_file = PathOf("schedules.json");
			Options::Preferences::PreferencesSettings preferences;
			preferences.preferences_file = PathOf("preferences.json");

			settings.Set(Options::Backup::BackupSettings::AreaName(), Options::Backup::BackupSettings{ Request });
			settings.Set(Options::Scheduling::SchedulingSettings::AreaName(), std::move(scheduling));
			settings.Set(Options::Preferences::PreferencesSettings::AreaName(), std::move(preferences));
			return Backup::RunRequestedCommand(settings);
		}
	};
}
// unnamed namespace

BOOST_FIXTURE_TEST_SUITE(TestSuite_BackupCommand, CommandFixture)

BOOST_AUTO_TEST_CASE(NothingRequested_StartsTheApplication)
{
	BOOST_CHECK(!Run().has_value());
}

BOOST_AUTO_TEST_CASE(BackupThenRestore_WithAPassphraseFile)
{
	Request.backup_to = PathOf("backup.json");
	Request.passphrase_file = PathOf("passphrase");
	BOOST_REQUIRE(EXIT_SUCCESS == Run());
	BOOST_CHECK(std::string::npos != Output.str().find("encrypted"));
	BOOST_CHECK(std::string::npos == Read("backup.json").find("Morning"));

	Write("schedules.json", "[]");
	Request.backup_to.clear();
	Request.restore_from = PathOf("backup.json");
	BOOST_REQUIRE(EXIT_SUCCESS == Run());
	BOOST_CHECK(std::string::npos != Read("schedules.json").find("Morning"));
	BOOST_CHECK(std::string::npos != Output.str().find("Restored schedules are disabled"));
}

BOOST_AUTO_TEST_CASE(Failures_ReturnAFailureCodeAndSayWhy)
{
	Request.restore_from = PathOf("absent.json");
	BOOST_CHECK(EXIT_FAILURE == Run());

	Request.restore_from = PathOf("schedules.json");
	BOOST_CHECK(EXIT_FAILURE == Run());
	BOOST_CHECK(std::string::npos != Output.str().find("not an Aqualink Automate backup"));

	Request = {};
	Request.backup_to = PathOf("backup.json");
	Request.passphrase_file = PathOf("absent-passphrase");
	BOOST_CHECK(EXIT_FAILURE == Run());

	Write("passphrase", "short");
	Request.passphrase_file = PathOf("passphrase");
	BOOST_CHECK(EXIT_FAILURE == Run());
	BOOST_CHECK(!fs::exists(Root / "backup.json"));

	Request = {};
	Request.backup_history_to = PathOf("history-copy.db");
	BOOST_CHECK(EXIT_FAILURE == Run());

	Request = {};
	Request.restore_history_from = PathOf("schedules.json");
	BOOST_CHECK(EXIT_FAILURE == Run());
}

BOOST_AUTO_TEST_SUITE_END()
