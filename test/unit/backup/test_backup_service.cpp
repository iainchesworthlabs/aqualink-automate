#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <memory>
#include <optional>
#include <string>

#include <boost/test/unit_test.hpp>

#include <nlohmann/json.hpp>

#include "auth/api_key_store.h"
#include "auth/group_store.h"
#include "auth/kiosk_store.h"
#include "auth/user_store.h"
#include "backup/backup_service.h"
#include "history/sqlite_db.h"
#include "options/saved_settings.h"

using namespace AqualinkAutomate;
namespace fs = std::filesystem;

namespace
{
	constexpr std::string_view PASSPHRASE{ "correct horse battery" };
	constexpr std::string_view PASSWORD_HASH{ "$argon2id$hash-of-the-admin" };

	std::string ReadAll(const fs::path& file)
	{
		std::ifstream in(file, std::ios::binary);
		return { std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>() };
	}

	void WriteAll(const fs::path& file, const std::string& contents)
	{
		fs::create_directories(file.parent_path());
		std::ofstream(file, std::ios::binary) << contents;
	}

	nlohmann::json ReadJson(const fs::path& file)
	{
		return nlohmann::json::parse(ReadAll(file));
	}

	Backup::SectionOutcome OutcomeOf(const std::vector<Backup::SectionReport>& sections, std::string_view name)
	{
		const auto it = std::ranges::find(sections, name, &Backup::SectionReport::Name);
		BOOST_REQUIRE(sections.end() != it);
		return it->Outcome;
	}

	// One installation with every kind of state, and a second one that is empty.
	struct BackupFixture
	{
		fs::path Root{ fs::temp_directory_path() / "aqualink_backup_tests" };
		Backup::StatePaths Source{ PathsIn(Root / "source") };
		Backup::StatePaths Target{ PathsIn(Root / "target") };
		std::string AdminId;

		BackupFixture()
		{
			fs::remove_all(Root);
			fs::create_directories(Source.AuthDirectory);
			fs::create_directories(Target.AuthDirectory);

			WriteAll(Source.ConfigFile, "# old: mqtt-password = commented-secret\nhttp-port = 9000\nmqtt-password = config-secret\n api-auth-token=config-token \n");
			WriteAll(Source.SettingsFile, "mqtt-host = saved-broker\nmqtt-password = settings-secret\n");
			WriteAll(Source.SchedulesFile, R"([{ "uuid": "s1", "name": "Morning", "enabled": true, "days_of_week": 127, "time_local": "06:30", "action": { "type": "button_on", "target": "Filter Pump" } }])");
			WriteAll(Source.PreferencesFile, R"({ "temperature_units": "Fahrenheit", "alert": { "salt_low_ppm": 2900, "webhook_url": "https://example.com/webhook-secret" }, "label_overrides": { "Aux1": "Pool Light" } })");
			WriteAll(Source.EquipmentCacheFile, R"({ "devices": [ { "label": "Filter Pump" } ] })");

			std::string error;
			auto users = Auth::UserStore::Load(Source.AuthDirectory / "users.json");
			BOOST_REQUIRE(users.Create({ .Username = "admin", .PasswordHash = std::string{ PASSWORD_HASH }, .Groups = { "Administrators" } }, error));
			AdminId = users.All().front().Id;
			(void)Auth::GroupStore::Load(Source.AuthDirectory / "groups.json");
			auto kiosk = Auth::KioskStore::Load(Source.AuthDirectory / "kiosk.json");
			kiosk.Configure("pin-hash-secret", "Guests");
		}

		~BackupFixture()
		{
			std::error_code ignored;
			fs::remove_all(Root, ignored);
		}

		static Backup::StatePaths PathsIn(const fs::path& directory)
		{
			return {
				.ConfigFile = directory / "app.conf",
				.SettingsFile = directory / "settings.conf",
				.SchedulesFile = directory / "schedules.json",
				.PreferencesFile = directory / "preferences.json",
				.EquipmentCacheFile = directory / "equipment-cache.json",
				.AuthDirectory = directory / "auth",
				.HistoryDatabase = directory / "history.db"
			};
		}

		// Through the text form, as a real backup goes.
		nlohmann::json MakeBackup(bool with_secrets) const
		{
			const auto passphrase = with_secrets ? std::optional<std::string>{ PASSPHRASE } : std::nullopt;
			const auto contents = Backup::CreateBackup(Source, with_secrets);
			BOOST_REQUIRE(contents.has_value());
			const auto text = Backup::SerialiseBackup(contents->Document, passphrase);
			BOOST_REQUIRE(text.has_value());
			auto document = Backup::ParseBackup(*text, passphrase);
			BOOST_REQUIRE(document.has_value());
			return *document;
		}

		static void CheckNoLeftovers(const fs::path& directory)
		{
			for (const auto& entry : fs::recursive_directory_iterator(directory))
			{
				const auto extension = entry.path().extension();
				BOOST_CHECK_MESSAGE((".restore" != extension) && (".tmp" != extension), entry.path().string() << " was left behind");
			}
		}
	};
}
// unnamed namespace

BOOST_FIXTURE_TEST_SUITE(TestSuite_BackupService, BackupFixture)

BOOST_AUTO_TEST_CASE(PlainBackup_ContainsNoSecrets)
{
	const auto contents = Backup::CreateBackup(Source, /*include_secrets=*/false);
	BOOST_REQUIRE(contents.has_value());
	const auto text = Backup::SerialiseBackup(contents->Document, std::nullopt);
	BOOST_REQUIRE(text.has_value());

	for (const std::string_view secret : { "commented-secret", "config-secret", "config-token", "settings-secret", "webhook-secret", "pin-hash-secret", "hash-of-the-admin" })
	{
		BOOST_CHECK_MESSAGE(std::string::npos == text->find(secret), secret << " is in the backup");
	}

	BOOST_CHECK_EQUAL(contents->Document["sections"]["configuration"].get<std::string>(), "http-port = 9000\n");
	BOOST_CHECK(Backup::SectionOutcome::Done == OutcomeOf(contents->Sections, "schedules"));
	BOOST_CHECK(Backup::SectionOutcome::NeedsPassphrase == OutcomeOf(contents->Sections, "users"));
	BOOST_CHECK(Backup::SectionOutcome::NotPresent == OutcomeOf(contents->Sections, "api_keys") || Backup::SectionOutcome::NeedsPassphrase == OutcomeOf(contents->Sections, "api_keys"));
}

BOOST_AUTO_TEST_CASE(FiltrationRuns_AreRestoredOnlyWithTheEnabledSchedules)
{
	auto backup = MakeBackup(true);
	backup["sections"]["schedules"].push_back(nlohmann::json::parse(R"({ "filtration_run": { "target": "Filter Pump", "days_of_week": 127, "on_local": "11:00", "off_local": "15:00" } })"));

	BOOST_REQUIRE(Backup::RestoreBackup(backup, Target, {}).has_value());
	BOOST_CHECK_EQUAL(nlohmann::json::parse(ReadAll(Target.SchedulesFile)).size(), 1U);

	BOOST_REQUIRE(Backup::RestoreBackup(backup, Target, { .KeepSchedulesEnabled = true }).has_value());
	const auto restored = nlohmann::json::parse(ReadAll(Target.SchedulesFile));
	BOOST_REQUIRE_EQUAL(restored.size(), 2U);
	BOOST_CHECK_EQUAL(restored[1]["filtration_run"]["off_local"].get<std::string>(), "15:00");
}

BOOST_AUTO_TEST_CASE(SecretsCannotBeSavedUnencrypted)
{
	const auto contents = Backup::CreateBackup(Source, /*include_secrets=*/true);
	BOOST_REQUIRE(contents.has_value());

	const auto text = Backup::SerialiseBackup(contents->Document, std::nullopt);
	BOOST_REQUIRE(!text.has_value());
	BOOST_CHECK_EQUAL(text.error().Code, "backup_passphrase_required");
}

BOOST_AUTO_TEST_CASE(EncryptedBackup_RestoresAnEmptyInstallation)
{
	WriteAll(Target.AuthDirectory / "sessions.json", "{}");
	WriteAll(Target.AuthDirectory / "jwt-signing.key", "{}");

	const auto result = Backup::RestoreBackup(MakeBackup(true), Target, {});
	BOOST_REQUIRE(result.has_value());

	const auto schedules = ReadJson(Target.SchedulesFile);
	BOOST_REQUIRE_EQUAL(schedules.size(), 1u);
	BOOST_CHECK_EQUAL(schedules[0]["uuid"].get<std::string>(), "s1");
	BOOST_CHECK_EQUAL(schedules[0]["enabled"].get<bool>(), false);

	BOOST_CHECK(ReadJson(Source.PreferencesFile) == ReadJson(Target.PreferencesFile));
	BOOST_CHECK(ReadJson(Source.EquipmentCacheFile) == ReadJson(Target.EquipmentCacheFile));
	BOOST_CHECK(Options::ReadSavedSettings(Source.SettingsFile).value() == Options::ReadSavedSettings(Target.SettingsFile).value());

	const auto users = Auth::UserStore::Load(Target.AuthDirectory / "users.json");
	const auto admin = users.FindByUsername("admin");
	BOOST_REQUIRE(admin.has_value());
	BOOST_CHECK_EQUAL(admin->Id, AdminId);
	BOOST_CHECK_EQUAL(admin->PasswordHash, PASSWORD_HASH);
	BOOST_CHECK(Auth::KioskStore::Load(Target.AuthDirectory / "kiosk.json").Enabled());

	// Everyone signs in again.
	BOOST_CHECK(!fs::exists(Target.AuthDirectory / "sessions.json"));
	BOOST_CHECK(!fs::exists(Target.AuthDirectory / "jwt-signing.key"));

	// The configuration in use is never replaced.
	BOOST_CHECK(!fs::exists(Target.ConfigFile));
	BOOST_CHECK_EQUAL(ReadAll(result->ConfigurationCopy), ReadAll(Source.ConfigFile));

	CheckNoLeftovers(Root / "target");
}

BOOST_AUTO_TEST_CASE(SchedulesStayEnabledOnRequest)
{
	BOOST_REQUIRE(Backup::RestoreBackup(MakeBackup(false), Target, { .KeepSchedulesEnabled = true }).has_value());
	BOOST_CHECK_EQUAL(ReadJson(Target.SchedulesFile)[0]["enabled"].get<bool>(), true);
}

BOOST_AUTO_TEST_CASE(PlainRestore_KeepsTheCurrentSecretsAndAccounts)
{
	WriteAll(Target.PreferencesFile, R"({ "alert": { "webhook_url": "https://example.com/current" } })");

	const auto result = Backup::RestoreBackup(MakeBackup(false), Target, {});
	BOOST_REQUIRE(result.has_value());

	const auto preferences = ReadJson(Target.PreferencesFile);
	BOOST_CHECK_EQUAL(preferences["alert"]["webhook_url"].get<std::string>(), "https://example.com/current");
	BOOST_CHECK_EQUAL(preferences["alert"]["salt_low_ppm"].get<int>(), 2900);
	BOOST_CHECK(!fs::exists(Target.AuthDirectory / "users.json"));

	// The broker password stays, but only for the same broker.
	const auto restored_password = [this](const std::string& current_host)
	{
		WriteAll(Target.SettingsFile, "mqtt-host = " + current_host + "\nmqtt-password = current-secret\n");
		BOOST_REQUIRE(Backup::RestoreBackup(MakeBackup(false), Target, {}).has_value());
		return Options::ReadSavedSettings(Target.SettingsFile).value().contains("mqtt-password");
	};
	BOOST_CHECK(restored_password("saved-broker"));
	BOOST_CHECK(!restored_password("another-broker"));

	// The replaced file is kept.
	BOOST_CHECK(std::string::npos != ReadAll(result->PreviousState / "preferences.json").find("current"));
}

BOOST_AUTO_TEST_CASE(AnyInvalidSection_ChangesNothing)
{
	WriteAll(Target.SchedulesFile, "[]");
	WriteAll(Target.PreferencesFile, "{}");
	const auto good = MakeBackup(true);

	const auto rejects = [&](auto&& change)
	{
		auto document = good;
		change(document["sections"]);
		const auto result = Backup::RestoreBackup(document, Target, {});
		BOOST_REQUIRE(!result.has_value());
		BOOST_CHECK_EQUAL(result.error().Code, "restore_invalid_section");
		BOOST_CHECK_EQUAL(ReadAll(Target.SchedulesFile), "[]");
		BOOST_CHECK_EQUAL(ReadAll(Target.PreferencesFile), "{}");
		BOOST_CHECK(!fs::exists(Target.AuthDirectory / "users.json"));
		CheckNoLeftovers(Root / "target");
	};

	rejects([](auto& s) { s["schedules"] = nlohmann::json::object(); });
	rejects([](auto& s) { s["schedules"][0]["time_local"] = "25:00"; });
	rejects([](auto& s) { s["preferences"]["alert"]["salt_low_ppm"] = -1; });
	rejects([](auto& s) { s["equipment_cache"]["devices"] = 5; });
	rejects([](auto& s) { s["saved_settings"]["config"] = "/etc/passwd"; });
	rejects([](auto& s) { s["saved_settings"] = "text"; });
	rejects([](auto& s) { s["groups"]["schema_version"] = 99; });
	rejects([](auto& s) { s["api_keys"] = "text"; });
	rejects([](auto& s) { s["users"]["users"] = nlohmann::json::array(); });    // Would re-open first-run setup.
	rejects([](auto& s) { s["users"]["users"][0]["disabled"] = true; });        // Would leave no administrator.
	rejects([](auto& s) { s["users"]["users"][0]["groups"] = 7; });
}

BOOST_AUTO_TEST_CASE(FailedReplace_PutsBackWhatWasAlreadyReplaced)
{
	WriteAll(Target.SchedulesFile, "[]");
	fs::create_directories(Target.EquipmentCacheFile / "in-the-way");   // Cannot be replaced by a file.

	const auto result = Backup::RestoreBackup(MakeBackup(false), Target, {});

	BOOST_REQUIRE(!result.has_value());
	BOOST_CHECK_EQUAL(result.error().Code, "restore_write_failed");
	BOOST_CHECK_EQUAL(ReadAll(Target.SchedulesFile), "[]");
	BOOST_CHECK(!fs::exists(Target.PreferencesFile));                   // It did not exist before.
}

BOOST_AUTO_TEST_CASE(FeaturesThatAreOff_AreReportedAndSkipped)
{
	auto partial = Target;
	partial.SchedulesFile.clear();
	partial.AuthDirectory.clear();

	const auto result = Backup::RestoreBackup(MakeBackup(true), partial, {});
	BOOST_REQUIRE(result.has_value());
	BOOST_CHECK(Backup::SectionOutcome::NotConfigured == OutcomeOf(result->Sections, "schedules"));
	BOOST_CHECK(Backup::SectionOutcome::NotConfigured == OutcomeOf(result->Sections, "users"));
	BOOST_CHECK(Backup::SectionOutcome::Done == OutcomeOf(result->Sections, "preferences"));

	const auto nowhere = Backup::RestoreBackup(MakeBackup(true), {}, {});
	BOOST_REQUIRE(!nowhere.has_value());
	BOOST_CHECK_EQUAL(nowhere.error().Code, "restore_no_state");
}

BOOST_AUTO_TEST_CASE(UnreadableSource_FailsInsteadOfMakingAPartialBackup)
{
	WriteAll(Source.SchedulesFile, "[ damaged");
	const auto damaged = Backup::CreateBackup(Source, false);
	BOOST_REQUIRE(!damaged.has_value());
	BOOST_CHECK_EQUAL(damaged.error().Code, "backup_source_unreadable");

	fs::remove(Source.SchedulesFile);
	fs::remove(Source.ConfigFile);
	BOOST_CHECK(!Backup::CreateBackup(Source, false).has_value());
}

BOOST_AUTO_TEST_CASE(Parse_RejectsOtherFilesAndNewerVersions)
{
	const auto code_for = [](const std::string& text, const std::optional<std::string>& passphrase = std::nullopt)
	{
		const auto parsed = Backup::ParseBackup(text, passphrase);
		return parsed.has_value() ? std::string{} : parsed.error().Code;
	};

	BOOST_CHECK_EQUAL(code_for("not json"), "backup_invalid");
	BOOST_CHECK_EQUAL(code_for("[]"), "backup_invalid");
	BOOST_CHECK_EQUAL(code_for(R"({ "format": "something-else", "format_version": 1 })"), "backup_invalid");
	BOOST_CHECK_EQUAL(code_for(R"({ "format": "aqualink-automate-backup", "format_version": 1 })"), "backup_invalid");
	BOOST_CHECK_EQUAL(code_for(R"({ "format": "aqualink-automate-backup", "format_version": 2, "sections": {} })"), "backup_newer_version");
	BOOST_CHECK_EQUAL(code_for(std::string(Backup::MAX_BACKUP_BYTES + 1, ' ')), "backup_invalid");

	const auto contents = Backup::CreateBackup(Source, true);
	BOOST_REQUIRE(contents.has_value());
	const auto encrypted = Backup::SerialiseBackup(contents->Document, std::string{ PASSPHRASE });
	BOOST_REQUIRE(encrypted.has_value());
	BOOST_CHECK_EQUAL(code_for(*encrypted), "backup_passphrase_required");
	BOOST_CHECK_EQUAL(code_for(*encrypted, "not the passphrase"), "backup_wrong_passphrase");
}

BOOST_AUTO_TEST_CASE(History_RoundTripIncludesUncommittedLog_AndKeepsThePreviousDatabase)
{
	const auto create = [](const fs::path& file, double value) -> std::unique_ptr<History::SqliteDb>
	{
		auto db = std::make_unique<History::SqliteDb>(file.string());
		db->Exec("PRAGMA journal_mode=WAL; CREATE TABLE series (id INTEGER PRIMARY KEY, key TEXT, unit TEXT, label TEXT); CREATE TABLE samples (series_id INTEGER, ts INTEGER, value REAL);");
		db->Exec("INSERT INTO series (id, key) VALUES (1, 'pool'); INSERT INTO samples VALUES (1, 100, " + std::to_string(value) + ");");
		return db;
	};
	const auto value_in = [](const fs::path& file)
	{
		History::SqliteDb db(file.string());
		History::SqliteStmt query(db, "SELECT value FROM samples");
		BOOST_REQUIRE(query.Step());
		return query.ColumnDouble(0);
	};

	const auto running = create(Source.HistoryDatabase, 27.5);   // Still open: the row is only in the log.
	const auto copy = Root / "history-copy.db";
	BOOST_REQUIRE(Backup::BackUpHistory(Source, copy).has_value());
	BOOST_CHECK_EQUAL(value_in(copy), 27.5);

	create(Target.HistoryDatabase, 10.0).reset();
	BOOST_REQUIRE(Backup::RestoreHistory(copy, Target).has_value());
	BOOST_CHECK_EQUAL(value_in(Target.HistoryDatabase), 27.5);
	BOOST_CHECK_EQUAL(value_in(fs::path{ Target.HistoryDatabase }.concat(".before-restore")), 10.0);

	WriteAll(Root / "not-a-database", "text");
	const auto invalid = Backup::RestoreHistory(Root / "not-a-database", Target);
	BOOST_REQUIRE(!invalid.has_value());
	BOOST_CHECK_EQUAL(invalid.error().Code, "history_invalid");
	BOOST_CHECK_EQUAL(value_in(Target.HistoryDatabase), 27.5);
	CheckNoLeftovers(Root / "target");

	fs::remove(Target.HistoryDatabase);
	BOOST_CHECK(!Backup::BackUpHistory(Target, Root / "none.db").has_value());
	BOOST_CHECK(!Backup::RestoreHistory(copy, {}).has_value());
}

BOOST_AUTO_TEST_SUITE_END()
