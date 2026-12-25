#include <string>
#include <vector>

#include <boost/program_options.hpp>
#include <boost/test/unit_test.hpp>

#include "exceptions/exception_options_conflictingoptions.h"
#include "options/options_alerting_options.h"
#include "options/options_backup_options.h"
#include "options/options_matter_options.h"
#include "options/options_mqtt_options.h"
#include "options/options_web_options.h"
#include "options/secret_options.h"

using namespace AqualinkAutomate;
namespace po = boost::program_options;

namespace
{
	po::variables_map ParseBackupOptions(const Options::Backup::OptionsProcessor& processor, const std::vector<const char*>& args)
	{
		po::options_description desc;
		desc.add(processor.Options());

		po::variables_map vm;
		po::store(po::parse_command_line(static_cast<int>(args.size()), args.data(), desc), vm);
		po::notify(vm);
		return vm;
	}
}

BOOST_AUTO_TEST_SUITE(TestSuite_BackupOptions)

BOOST_AUTO_TEST_CASE(Test_BackupOptions_DefaultsRequestNothing)
{
	const Options::Backup::OptionsProcessor processor;
	auto vm = ParseBackupOptions(processor, { "program" });
	BOOST_CHECK_NO_THROW(processor.Validate(vm));

	const auto settings = processor.Process(vm);
	BOOST_REQUIRE(settings.has_value());
	BOOST_CHECK(settings->backup_to.empty());
	BOOST_CHECK(settings->restore_from.empty());
	BOOST_CHECK(!settings->restore_schedules_enabled);
}

BOOST_AUTO_TEST_CASE(Test_BackupOptions_ReadsEveryValue)
{
	const Options::Backup::OptionsProcessor processor;

	auto backup_vm = ParseBackupOptions(processor, { "program", "--backup-to", "b", "--backup-history-to", "h", "--backup-passphrase-file", "p" });
	BOOST_CHECK_NO_THROW(processor.Validate(backup_vm));
	const auto backup = processor.Process(backup_vm);
	BOOST_REQUIRE(backup.has_value());
	BOOST_CHECK_EQUAL(backup->backup_to, "b");
	BOOST_CHECK_EQUAL(backup->backup_history_to, "h");
	BOOST_CHECK_EQUAL(backup->passphrase_file, "p");

	auto restore_vm = ParseBackupOptions(processor, { "program", "--restore-from", "b", "--restore-history-from", "h", "--restore-schedules-enabled" });
	BOOST_CHECK_NO_THROW(processor.Validate(restore_vm));
	const auto restore = processor.Process(restore_vm);
	BOOST_REQUIRE(restore.has_value());
	BOOST_CHECK_EQUAL(restore->restore_from, "b");
	BOOST_CHECK_EQUAL(restore->restore_history_from, "h");
	BOOST_CHECK(restore->restore_schedules_enabled);
}

BOOST_AUTO_TEST_CASE(Test_BackupOptions_BackupAndRestoreConflict)
{
	const Options::Backup::OptionsProcessor processor;
	const auto vm = ParseBackupOptions(processor, { "program", "--backup-to", "b", "--restore-history-from", "h" });
	BOOST_CHECK_THROW(processor.Validate(vm), Exceptions::Options_ConflictingOptions);
}

BOOST_AUTO_TEST_CASE(Test_SecretOptions_CoverEveryCredentialLikeOption)
{
	// Constructing a processor registers its options.
	const Options::Alerting::OptionsProcessor alerting;
	const Options::Matter::OptionsProcessor matter;
	const Options::Mqtt::OptionsProcessor mqtt;
	const Options::Web::OptionsProcessor web;

	for (const auto& option : Options::AppOption::RegisteredOptions())
	{
		if (option.long_name.starts_with("test-"))
		{
			continue;   // Registered by the tests of the option registry.
		}
		const bool names_a_file = option.long_name.ends_with("-file");
		for (const std::string_view word : { "password", "passphrase", "passcode", "token", "secret" })
		{
			if (!names_a_file && (std::string::npos != option.long_name.find(word)))
			{
				BOOST_CHECK_MESSAGE(Options::IsSecretOption(option.long_name), option.long_name << " looks like a credential; add it to SECRET_OPTIONS");
			}
		}
	}
}

BOOST_AUTO_TEST_SUITE_END()
