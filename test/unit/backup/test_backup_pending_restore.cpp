#include <filesystem>
#include <fstream>
#include <string>

#include <boost/test/unit_test.hpp>

#include <nlohmann/json.hpp>

#include "backup/pending_restore.h"

using namespace AqualinkAutomate;
namespace fs = std::filesystem;

namespace
{
	const std::string CURRENT_SCHEDULES{ R"([{ "uuid": "old", "name": "Old", "enabled": true, "days_of_week": 127, "time_local": "07:00", "action": { "type": "button_on", "target": "Aux1" } }])" };

	nlohmann::json BackupWithSchedules(const nlohmann::json& schedules)
	{
		return {
			{ "format", Backup::BACKUP_FORMAT },
			{ "format_version", Backup::BACKUP_FORMAT_VERSION },
			{ "application_version", "1.2.3" },
			{ "created_unix", 1700000000 },
			{ "sections", { { "schedules", schedules } } }
		};
	}

	const nlohmann::json RESTORED_SCHEDULES = nlohmann::json::parse(R"([{ "uuid": "new", "name": "New", "enabled": true, "days_of_week": 127, "time_local": "06:30", "action": { "type": "button_on", "target": "Aux2" } }])");

	struct PendingRestoreFixture
	{
		fs::path Root{ fs::temp_directory_path() / "aqualink_pending_restore_tests" };
		Backup::StatePaths Paths{ .SchedulesFile = Root / "schedules.json", .AuthDirectory = Root / "auth" };

		PendingRestoreFixture()
		{
			fs::remove_all(Root);
			fs::create_directories(Paths.AuthDirectory);
			std::ofstream(Paths.SchedulesFile) << CURRENT_SCHEDULES;
		}

		~PendingRestoreFixture()
		{
			std::error_code ignored;
			fs::remove_all(Root, ignored);
		}

		std::string CurrentScheduleId() const
		{
			std::ifstream in(Paths.SchedulesFile);
			return nlohmann::json::parse(in)[0]["uuid"].get<std::string>();
		}
	};
}
// unnamed namespace

BOOST_FIXTURE_TEST_SUITE(TestSuite_BackupPendingRestore, PendingRestoreFixture)

BOOST_AUTO_TEST_CASE(SavedRestore_ChangesNothingUntilItIsApplied)
{
	BOOST_REQUIRE(Backup::SavePendingRestore(BackupWithSchedules(RESTORED_SCHEDULES), Paths, {}).has_value());
	BOOST_CHECK_EQUAL(CurrentScheduleId(), "old");

	const auto pending = Backup::DescribePendingRestore(Paths);
	BOOST_REQUIRE(pending.is_object());
	BOOST_CHECK_EQUAL(pending["created_unix"].get<int>(), 1700000000);
	BOOST_CHECK(!pending.contains("backup"));
	BOOST_CHECK(Backup::DescribeLastRestore(Paths).is_null());

	Backup::ApplyPendingRestore(Paths);
	BOOST_CHECK_EQUAL(CurrentScheduleId(), "new");
	BOOST_CHECK(Backup::DescribePendingRestore(Paths).is_null());

	const auto result = Backup::DescribeLastRestore(Paths);
	BOOST_REQUIRE(result.is_object());
	BOOST_CHECK(result["success"].get<bool>());
	BOOST_CHECK(fs::exists(fs::path{ result["previous_state"].get<std::string>() } / "schedules.json"));
}

BOOST_AUTO_TEST_CASE(AppliedRestore_IsNotRepeatedAtTheNextStart)
{
	BOOST_REQUIRE(Backup::SavePendingRestore(BackupWithSchedules(RESTORED_SCHEDULES), Paths, {}).has_value());
	Backup::ApplyPendingRestore(Paths);
	std::ofstream(Paths.SchedulesFile, std::ios::trunc) << CURRENT_SCHEDULES;

	Backup::ApplyPendingRestore(Paths);
	BOOST_CHECK_EQUAL(CurrentScheduleId(), "old");
}

BOOST_AUTO_TEST_CASE(SchedulesStayEnabled_OnlyWhenRequested)
{
	const auto is_enabled = [this](bool keep)
	{
		BOOST_REQUIRE(Backup::SavePendingRestore(BackupWithSchedules(RESTORED_SCHEDULES), Paths, { .KeepSchedulesEnabled = keep }).has_value());
		Backup::ApplyPendingRestore(Paths);
		std::ifstream in(Paths.SchedulesFile);
		return nlohmann::json::parse(in)[0]["enabled"].get<bool>();
	};

	BOOST_CHECK(!is_enabled(false));
	BOOST_CHECK(is_enabled(true));
}

BOOST_AUTO_TEST_CASE(InvalidBackup_IsNotSaved)
{
	const auto saved = Backup::SavePendingRestore(BackupWithSchedules("not a list"), Paths, {});
	BOOST_REQUIRE(!saved.has_value());
	BOOST_CHECK_EQUAL(saved.error().Code, "restore_invalid_section");
	BOOST_CHECK(Backup::DescribePendingRestore(Paths).is_null());
}

BOOST_AUTO_TEST_CASE(DamagedPendingFile_IsDiscardedAndReported)
{
	std::ofstream(Paths.AuthDirectory / "pending-restore.json") << "{ \"backup\": ";

	Backup::ApplyPendingRestore(Paths);
	BOOST_CHECK_EQUAL(CurrentScheduleId(), "old");
	BOOST_CHECK(!fs::exists(Paths.AuthDirectory / "pending-restore.json"));

	const auto result = Backup::DescribeLastRestore(Paths);
	BOOST_REQUIRE(result.is_object());
	BOOST_CHECK(!result["success"].get<bool>());
	BOOST_CHECK_EQUAL(result["code"].get<std::string>(), "backup_invalid");
}

BOOST_AUTO_TEST_CASE(Cancel_RemovesThePendingRestore)
{
	BOOST_REQUIRE(Backup::SavePendingRestore(BackupWithSchedules(RESTORED_SCHEDULES), Paths, {}).has_value());
	BOOST_CHECK(Backup::CancelPendingRestore(Paths).value_or(false));
	BOOST_CHECK(!Backup::CancelPendingRestore(Paths).value_or(true));

	Backup::ApplyPendingRestore(Paths);
	BOOST_CHECK_EQUAL(CurrentScheduleId(), "old");
}

BOOST_AUTO_TEST_SUITE_END()
