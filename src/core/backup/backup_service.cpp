#include <algorithm>
#include <array>
#include <chrono>
#include <cstdint>
#include <format>
#include <fstream>
#include <iterator>
#include <system_error>
#include <utility>

#include "application/secure_runtime_paths.h"
#include "auth/api_key_store.h"
#include "auth/group_store.h"
#include "auth/kiosk_store.h"
#include "auth/user_store.h"
#include "backup/backup_crypto.h"
#include "backup/backup_service.h"
#include "history/sqlite_db.h"
#include "kernel/hub_locator.h"
#include "kernel/preferences_hub.h"
#include "logging/logging.h"
#include "options/options_preferences_options.h"
#include "options/saved_settings.h"
#include "options/secret_options.h"
#include "preferences/preferences_service.h"
#include "preferences/user_preferences_store.h"
#include "scheduling/controller_schedule.h"
#include "scheduling/schedule.h"
#include "utility/atomic_file.h"
#include "version/version.h"

using namespace AqualinkAutomate::Logging;

namespace AqualinkAutomate::Backup
{

	namespace
	{
		namespace fs = std::filesystem;

		// Section names: these are the wire format, so they must not change.
		constexpr std::string_view SECTION_CONFIGURATION{ "configuration" };
		constexpr std::string_view SECTION_SAVED_SETTINGS{ "saved_settings" };
		constexpr std::string_view SECTION_SCHEDULES{ "schedules" };
		constexpr std::string_view SECTION_PREFERENCES{ "preferences" };
		constexpr std::string_view SECTION_EQUIPMENT_CACHE{ "equipment_cache" };
		constexpr std::string_view SECTION_GROUPS{ "groups" };
		constexpr std::string_view SECTION_USER_PREFERENCES{ "user_preferences" };
		constexpr std::string_view SECTION_USERS{ "users" };
		constexpr std::string_view SECTION_API_KEYS{ "api_keys" };
		constexpr std::string_view SECTION_KIOSK{ "kiosk" };

		constexpr std::string_view RESTORED_CONFIGURATION_FILE{ "restored-configuration.conf" };

		struct JsonSection
		{
			std::string_view Name;
			fs::path File;
			bool Configured;
			bool Secret;       // Only in an encrypted backup.
			bool OwnerOnly;
		};

		std::vector<JsonSection> JsonSections(const StatePaths& paths)
		{
			const bool has_auth = !paths.AuthDirectory.empty();
			const auto plain = [](std::string_view name, const fs::path& file)
			{
				return JsonSection{ .Name = name, .File = file, .Configured = !file.empty(), .Secret = false, .OwnerOnly = false };
			};
			const auto auth = [&](std::string_view name, std::string_view file, bool secret)
			{
				return JsonSection{ .Name = name, .File = paths.AuthDirectory / file, .Configured = has_auth, .Secret = secret, .OwnerOnly = true };
			};

			return {
				plain(SECTION_SCHEDULES, paths.SchedulesFile),
				plain(SECTION_PREFERENCES, paths.PreferencesFile),
				plain(SECTION_EQUIPMENT_CACHE, paths.EquipmentCacheFile),
				auth(SECTION_GROUPS, "groups.json", false),
				auth(SECTION_USER_PREFERENCES, "user_preferences.json", false),
				auth(SECTION_USERS, "users.json", true),
				auth(SECTION_API_KEYS, "api-keys.json", true),
				auth(SECTION_KIOSK, "kiosk.json", true)
			};
		}

		std::unexpected<BackupError> Fail(std::string code, std::string message)
		{
			return std::unexpected(BackupError{ std::move(code), std::move(message) });
		}

		bool Exists(const fs::path& file)
		{
			std::error_code ignored;
			return !file.empty() && fs::is_regular_file(file, ignored);
		}

		std::optional<std::string> ReadText(const fs::path& file)
		{
			std::ifstream in(file, std::ios::binary);
			if (!in.is_open())
			{
				return std::nullopt;
			}

			std::string text{ std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>() };
			return in.bad() ? std::nullopt : std::optional{ std::move(text) };
		}

		std::string Trim(std::string_view text)
		{
			constexpr std::string_view BLANKS{ " \t\r\n" };
			const auto first = text.find_first_not_of(BLANKS);
			return (std::string_view::npos == first) ? std::string{} : std::string{ text.substr(first, text.find_last_not_of(BLANKS) - first + 1) };
		}

		// Keep only the "key = value" lines that are not credentials. Comments are
		// dropped too: an old password is often left in one.
		std::string RemoveSecretsFromConfiguration(std::string_view text)
		{
			std::string kept;

			for (std::size_t start = 0; start < text.size();)
			{
				const auto end = std::min(text.find('\n', start), text.size());
				const auto line = Trim(text.substr(start, end - start));
				start = end + 1;

				const auto equals = line.find('=');
				if (line.empty() || ('#' == line.front()) || (std::string::npos == equals) || Options::IsSecretOption(Trim(std::string_view{ line }.substr(0, equals))))
				{
					continue;
				}

				kept += line + "\n";
			}

			return kept;
		}

		void RemoveSecretsFromPreferences(nlohmann::json& preferences)
		{
			if (preferences.is_object() && preferences.contains("alert") && preferences["alert"].is_object())
			{
				preferences["alert"].erase("webhook_url");
			}
		}

		//---------------------------------------------------------------------
		// Validation: each section must be acceptable to the service that loads
		// it, because the services either ignore or refuse to start on bad data.
		//---------------------------------------------------------------------

		std::string InvalidSection(std::string_view name, std::string_view reason)
		{
			return std::format("the {} section is not valid: {}", name, reason);
		}

		std::expected<nlohmann::json, std::string> CheckSchedules(const nlohmann::json& section, bool keep_enabled)
		{
			if (!section.is_array())
			{
				return std::unexpected(InvalidSection(SECTION_SCHEDULES, "it is not a list"));
			}

			nlohmann::json checked = nlohmann::json::array();
			for (const auto& entry : section)
			{
				std::string error;
				if (Scheduling::IsFiltrationRunEntry(entry))
				{
					// The mark lets the app switch the pump on, so it obeys the same option as the schedules.
					const auto program = Scheduling::FiltrationRunFromJson(entry, error);
					if (!program.has_value())
					{
						return std::unexpected(InvalidSection(SECTION_SCHEDULES, error));
					}
					if (keep_enabled) { checked.push_back(Scheduling::FiltrationRunToJson(*program)); }
					continue;
				}

				auto schedule = Scheduling::FromJson(entry, error);
				if (!schedule.has_value())
				{
					return std::unexpected(InvalidSection(SECTION_SCHEDULES, error));
				}

				schedule->enabled = schedule->enabled && keep_enabled;
				checked.push_back(Scheduling::ToJson(*schedule));
			}
			return checked;
		}

		std::expected<nlohmann::json, std::string> CheckPreferences(nlohmann::json section, const fs::path& current_file)
		{
			Kernel::HubLocator hub_locator;
			hub_locator.Register(std::make_shared<Kernel::PreferencesHub>());
			Preferences::PreferencesService service(hub_locator, Options::Preferences::PreferencesSettings{});

			if (std::string error; !service.ApplyJson(section, error))
			{
				return std::unexpected(InvalidSection(SECTION_PREFERENCES, error));
			}

			// A backup without secrets has no webhook URL: keep the one in use.
			if (const bool has_webhook = section.contains("alert") && section["alert"].contains("webhook_url"); !has_webhook && Exists(current_file))
			{
				const auto current = nlohmann::json::parse(ReadText(current_file).value_or(""), nullptr, /*allow_exceptions=*/false);
				if (current.is_object() && current.contains("alert") && current["alert"].is_object() && current["alert"].contains("webhook_url"))
				{
					section["alert"]["webhook_url"] = current["alert"]["webhook_url"];
				}
			}
			return section;
		}

		std::expected<nlohmann::json, std::string> CheckEquipmentCache(const nlohmann::json& section)
		{
			if (!section.is_object() || (section.contains("devices") && !section["devices"].is_array()))
			{
				return std::unexpected(InvalidSection(SECTION_EQUIPMENT_CACHE, "it is not an equipment cache"));
			}
			return section;
		}

		// Returns the text of the settings file.
		std::expected<std::string, std::string> CheckSavedSettings(const nlohmann::json& section, const fs::path& current_file)
		{
			if (!section.is_object() || std::ranges::any_of(section, [](const nlohmann::json& value) { return !value.is_string(); }))
			{
				return std::unexpected(InvalidSection(SECTION_SAVED_SETTINGS, "it is not a list of settings"));
			}
			auto entries = section.get<Options::SettingsEntries>();

			// A backup without secrets has no broker password: keep the one in use, but
			// only for the same broker.
			constexpr std::string_view PASSWORD{ "mqtt-password" };
			constexpr std::string_view HOST{ "mqtt-host" };
			if (const auto host = entries.find(HOST); !entries.contains(PASSWORD) && (entries.end() != host))
			{
				if (const auto current = Options::ReadSavedSettings(current_file); current.has_value() && current->contains(PASSWORD) && current->contains(HOST) && (current->find(HOST)->second == host->second))
				{
					entries.emplace(PASSWORD, current->find(PASSWORD)->second);
				}
			}

			return Options::FormatSavedSettings(entries).transform_error([](const std::string& reason) { return InvalidSection(SECTION_SAVED_SETTINGS, reason); });
		}

		struct StagedFile
		{
			std::string_view Name;
			fs::path Target;
			fs::path Staged;
		};

		// Removes staged files that were not moved into place.
		class StagingArea
		{
		public:
			StagingArea() = default;
			StagingArea(const StagingArea&) = delete;
			StagingArea& operator=(const StagingArea&) = delete;

			~StagingArea()
			{
				for (const auto& file : m_Files)
				{
					std::error_code ignored;
					fs::remove(file.Staged, ignored);
				}
			}

			std::expected<void, std::string> Add(std::string_view name, const fs::path& target, std::string_view contents, Utility::FileAccess access)
			{
				std::error_code ignored;
				fs::create_directories(target.parent_path(), ignored);

				auto staged = fs::path{ target }.concat(".restore");
				if (auto written = Utility::WriteFileAtomically(staged, contents, access); !written.has_value())
				{
					return written;
				}

				m_Files.push_back({ name, target, std::move(staged) });
				return {};
			}

			// The staged version of `target`, or `target` itself when it is not being replaced.
			fs::path Effective(const fs::path& target) const
			{
				const auto it = std::ranges::find(m_Files, target, &StagedFile::Target);
				return (m_Files.end() == it) ? target : it->Staged;
			}

			bool Contains(std::string_view name) const
			{
				return std::ranges::find(m_Files, name, &StagedFile::Name) != m_Files.end();
			}

			const std::vector<StagedFile>& Files() const { return m_Files; }

		private:
			std::vector<StagedFile> m_Files;
		};

		// Load the staged authentication files with the real stores: at startup, those
		// stores refuse to continue on bad data, which would leave the app unusable.
		std::expected<void, std::string> CheckAuthentication(const StagingArea& staging, const fs::path& directory)
		{
			const auto is_staged = [&staging](std::string_view name) { return staging.Contains(name); };
			if (std::ranges::none_of(std::array{ SECTION_GROUPS, SECTION_USER_PREFERENCES, SECTION_USERS, SECTION_API_KEYS, SECTION_KIOSK }, is_staged))
			{
				return {};
			}

			try
			{
				const auto users = Auth::UserStore::Load(staging.Effective(directory / "users.json"));
				(void)Auth::ApiKeyStore::Load(staging.Effective(directory / "api-keys.json"));
				(void)Auth::KioskStore::Load(staging.Effective(directory / "kiosk.json"));
				(void)Preferences::UserPreferencesStore::Load(staging.Effective(directory / "user_preferences.json"));

				if (staging.Contains(SECTION_USERS) && users.Empty())
				{
					// An empty user list re-opens first-run setup to anyone.
					return std::unexpected(InvalidSection(SECTION_USERS, "it contains no users"));
				}

				if (!users.Empty())
				{
					// GroupStore::Load creates a missing file, so it is only used when needed.
					const auto groups = Auth::GroupStore::Load(staging.Effective(directory / "groups.json"));
					if (!users.HasEnabledAdmin(groups.Registry()))
					{
						return std::unexpected(std::string{ "the restored users and groups would leave no enabled administrator" });
					}
				}
			}
			catch (const std::exception& ex)
			{
				return std::unexpected(std::format("the authentication data is not valid: {}", ex.what()));
			}

			return {};
		}

		// Returns the problem with a candidate history database, or an empty string. The
		// database is closed again on return, so that the caller can move or remove it.
		std::string FindHistoryProblem(const fs::path& file)
		{
			try
			{
				History::SqliteDb database(file.string());
				History::SqliteStmt check(database, "PRAGMA quick_check");
				if (!check.Step() || ("ok" != check.ColumnText(0)))
				{
					return "the history database is damaged";
				}

				History::SqliteStmt columns(database, "SELECT s.key, v.ts, v.value FROM series s JOIN samples v ON v.series_id = s.id LIMIT 1");
				columns.Step();
				return {};
			}
			catch (const std::exception& ex)
			{
				return std::format("the file is not a history database: {}", ex.what());
			}
		}

		std::string TimestampForFileName()
		{
			return std::format("{:%Y%m%d-%H%M%S}", std::chrono::floor<std::chrono::seconds>(std::chrono::system_clock::now()));
		}

		std::expected<fs::path, std::string> CreatePreviousStateDirectory(const fs::path& parent)
		{
			const auto base = parent / std::format("before-restore-{}", TimestampForFileName());

			for (int attempt = 1; attempt <= 100; ++attempt)
			{
				const auto candidate = (1 == attempt) ? base : fs::path{ base }.concat(std::format("-{}", attempt));
				std::error_code ignored;
				if (!fs::exists(candidate, ignored) && Application::PrepareSecureDirectory(candidate))
				{
					return candidate;
				}
			}
			return std::unexpected(std::format("could not create a folder in {} for the current files", parent.string()));
		}

		// Move every staged file into place. If one fails, put back those already moved.
		std::expected<void, std::string> Commit(const StagingArea& staging, const fs::path& previous_state)
		{
			std::error_code ec;

			for (const auto& file : staging.Files())
			{
				if (Exists(file.Target) && !fs::copy_file(file.Target, previous_state / file.Target.filename(), ec))
				{
					return std::unexpected(std::format("could not copy {}: {}", file.Target.string(), ec.message()));
				}
			}

			std::vector<fs::path> replaced;
			for (const auto& file : staging.Files())
			{
				fs::rename(file.Staged, file.Target, ec);
				if (!ec)
				{
					replaced.push_back(file.Target);
					continue;
				}

				const auto reason = std::format("could not replace {}: {}", file.Target.string(), ec.message());
				for (const auto& target : replaced)
				{
					std::error_code undo_ec;
					if (const auto previous = previous_state / target.filename(); Exists(previous))
					{
						fs::copy_file(previous, target, fs::copy_options::overwrite_existing, undo_ec);
					}
					else
					{
						fs::remove(target, undo_ec);
					}

					if (undo_ec)
					{
						LogError(Channel::Main, [&] { return std::format("Restore: could not put back {}; a copy is in {}", target.string(), previous_state.string()); });
					}
				}
				return std::unexpected(reason);
			}

			return {};
		}

		// Check every section and write it next to its target, ready for Commit.
		std::expected<RestoreResult, BackupError> StageRestore(const nlohmann::json& document, const StatePaths& paths, const RestoreOptions& options, StagingArea& staging)
		{
			const auto state_directory = StateDirectory(paths);
			if (state_directory.empty())
			{
				return Fail("restore_no_state", "no state files are configured, so there is nowhere to restore to");
			}

			const auto& sections = document["sections"];
			RestoreResult result;

			for (const auto& section : JsonSections(paths))
			{
				if (!sections.contains(section.Name))
				{
					result.Sections.push_back({ std::string{ section.Name }, SectionOutcome::NotPresent });
					continue;
				}
				if (!section.Configured)
				{
					result.Sections.push_back({ std::string{ section.Name }, SectionOutcome::NotConfigured });
					continue;
				}

				std::expected<nlohmann::json, std::string> checked{ sections[section.Name] };
				if (SECTION_SCHEDULES == section.Name)
				{
					checked = CheckSchedules(sections[section.Name], options.KeepSchedulesEnabled);
				}
				else if (SECTION_PREFERENCES == section.Name)
				{
					checked = CheckPreferences(sections[section.Name], section.File);
				}
				else if (SECTION_EQUIPMENT_CACHE == section.Name)
				{
					checked = CheckEquipmentCache(sections[section.Name]);
				}

				if (!checked.has_value())
				{
					return Fail("restore_invalid_section", checked.error());
				}

				if (const auto staged = staging.Add(section.Name, section.File, checked->dump(2), section.OwnerOnly ? Utility::FileAccess::OwnerOnly : Utility::FileAccess::Default); !staged.has_value())
				{
					return Fail("restore_write_failed", staged.error());
				}
				result.Sections.push_back({ std::string{ section.Name }, SectionOutcome::Done });
			}

			auto saved_settings_outcome = SectionOutcome::NotPresent;
			if (sections.contains(SECTION_SAVED_SETTINGS))
			{
				saved_settings_outcome = paths.SettingsFile.empty() ? SectionOutcome::NotConfigured : SectionOutcome::Done;
			}
			if (SectionOutcome::Done == saved_settings_outcome)
			{
				const auto text = CheckSavedSettings(sections[SECTION_SAVED_SETTINGS], paths.SettingsFile);
				if (!text.has_value())
				{
					return Fail("restore_invalid_section", text.error());
				}
				if (const auto staged = staging.Add(SECTION_SAVED_SETTINGS, paths.SettingsFile, *text, Utility::FileAccess::OwnerOnly); !staged.has_value())
				{
					return Fail("restore_write_failed", staged.error());
				}
			}
			result.Sections.push_back({ std::string{ SECTION_SAVED_SETTINGS }, saved_settings_outcome });

			if (const auto valid = CheckAuthentication(staging, paths.AuthDirectory); !valid.has_value())
			{
				return Fail("restore_invalid_section", valid.error());
			}

			// The configuration is host-specific (ports, paths) and usually not writable by
			// the service, so it is saved next to the state for the user to compare.
			if (sections.contains(SECTION_CONFIGURATION) && sections[SECTION_CONFIGURATION].is_string())
			{
				result.ConfigurationCopy = state_directory / RESTORED_CONFIGURATION_FILE;
				if (const auto staged = staging.Add(SECTION_CONFIGURATION, result.ConfigurationCopy, sections[SECTION_CONFIGURATION].get<std::string>(), Utility::FileAccess::OwnerOnly); !staged.has_value())
				{
					return Fail("restore_write_failed", staged.error());
				}
				result.Sections.push_back({ std::string{ SECTION_CONFIGURATION }, SectionOutcome::Done });
			}
			else
			{
				result.Sections.push_back({ std::string{ SECTION_CONFIGURATION }, SectionOutcome::NotPresent });
			}

			return result;
		}
	}
	// unnamed namespace

	fs::path StateDirectory(const StatePaths& paths)
	{
		for (const auto& file : { paths.PreferencesFile, paths.SchedulesFile, paths.EquipmentCacheFile, paths.HistoryDatabase, paths.SettingsFile })
		{
			if (!file.empty())
			{
				return fs::absolute(file).parent_path();
			}
		}
		return paths.AuthDirectory;
	}

	std::expected<BackupContents, BackupError> CreateBackup(const StatePaths& paths, bool include_secrets)
	{
		BackupContents contents;
		nlohmann::json sections = nlohmann::json::object();

		for (const auto& section : JsonSections(paths))
		{
			auto outcome = SectionOutcome::Done;

			if (!section.Configured)
			{
				outcome = SectionOutcome::NotConfigured;
			}
			else if (!Exists(section.File))
			{
				outcome = SectionOutcome::NotPresent;
			}
			else if (section.Secret && !include_secrets)
			{
				outcome = SectionOutcome::NeedsPassphrase;
			}
			else
			{
				const auto text = ReadText(section.File);
				auto json = nlohmann::json::parse(text.value_or(""), nullptr, /*allow_exceptions=*/false, /*ignore_comments=*/true);
				if (json.is_discarded())
				{
					return Fail("backup_source_unreadable", std::format("{} cannot be read; repair or remove it, then try again", section.File.filename().string()));
				}

				if ((SECTION_PREFERENCES == section.Name) && !include_secrets)
				{
					RemoveSecretsFromPreferences(json);
				}
				sections[section.Name] = std::move(json);
			}

			contents.Sections.push_back({ std::string{ section.Name }, outcome });
		}

		auto saved_settings_outcome = SectionOutcome::NotConfigured;
		if (Exists(paths.SettingsFile))
		{
			auto entries = Options::ReadSavedSettings(paths.SettingsFile);
			if (!entries.has_value())
			{
				return Fail("backup_source_unreadable", entries.error());
			}
			if (!include_secrets)
			{
				std::erase_if(*entries, [](const auto& entry) { return Options::IsSecretOption(entry.first); });
			}
			sections[SECTION_SAVED_SETTINGS] = *entries;
			saved_settings_outcome = SectionOutcome::Done;
		}
		else if (!paths.SettingsFile.empty())
		{
			saved_settings_outcome = SectionOutcome::NotPresent;
		}
		contents.Sections.push_back({ std::string{ SECTION_SAVED_SETTINGS }, saved_settings_outcome });

		auto configuration_outcome = SectionOutcome::NotConfigured;
		if (!paths.ConfigFile.empty())
		{
			const auto text = ReadText(paths.ConfigFile);
			if (!text.has_value())
			{
				return Fail("backup_source_unreadable", std::format("{} cannot be read", paths.ConfigFile.filename().string()));
			}
			sections[SECTION_CONFIGURATION] = include_secrets ? *text : RemoveSecretsFromConfiguration(*text);
			configuration_outcome = SectionOutcome::Done;
		}
		contents.Sections.push_back({ std::string{ SECTION_CONFIGURATION }, configuration_outcome });

		contents.Document = {
			{ "format", BACKUP_FORMAT },
			{ "format_version", BACKUP_FORMAT_VERSION },
			{ "application_version", Version::VersionInfo::ProjectVersionFull() },
			{ "created_unix", std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch()).count() },
			{ "contains_secrets", include_secrets },
			{ "sections", std::move(sections) }
		};
		return contents;
	}

	std::expected<std::string, BackupError> SerialiseBackup(const nlohmann::json& document, const std::optional<std::string>& passphrase)
	{
		try
		{
			if (!passphrase.has_value())
			{
				if (document.value("contains_secrets", true))
				{
					return Fail("backup_passphrase_required", "a backup that contains secrets needs a passphrase");
				}
				return document.dump(2);
			}

			auto envelope = Encrypt(document.dump(), *passphrase);
			if (!envelope.has_value())
			{
				return std::unexpected(envelope.error());
			}
			(*envelope)["format"] = BACKUP_FORMAT;
			(*envelope)["format_version"] = BACKUP_FORMAT_VERSION;
			return envelope->dump(2);
		}
		catch (const nlohmann::json::exception& ex)
		{
			// dump() rejects text that is not UTF-8, which a configuration file can hold.
			return Fail("backup_source_unreadable", std::format("the state contains text that is not UTF-8: {}", ex.what()));
		}
	}

	std::expected<nlohmann::json, BackupError> ParseBackup(std::string_view text, const std::optional<std::string>& passphrase)
	{
		if (text.size() > MAX_BACKUP_BYTES)
		{
			return Fail("backup_invalid", "the file is too large to be a backup");
		}
		return OpenBackup(nlohmann::json::parse(text, nullptr, /*allow_exceptions=*/false), passphrase);
	}

	std::expected<nlohmann::json, BackupError> OpenBackup(nlohmann::json document, const std::optional<std::string>& passphrase)
	{
		const auto check_header = [](const nlohmann::json& candidate) -> std::optional<BackupError>
		{
			if (!candidate.is_object() || !candidate.contains("format") || (candidate["format"] != nlohmann::json(BACKUP_FORMAT))
				|| !candidate.contains("format_version") || !candidate["format_version"].is_number_unsigned())
			{
				return BackupError{ "backup_invalid", "the file is not an Aqualink Automate backup" };
			}
			if (candidate["format_version"].get<std::uint64_t>() != BACKUP_FORMAT_VERSION)
			{
				return BackupError{ "backup_newer_version", "the backup was made by a newer version of the application" };
			}
			return std::nullopt;
		};

		if (auto error = check_header(document); error.has_value())
		{
			return std::unexpected(std::move(*error));
		}

		if (document.contains("encryption"))
		{
			if (!passphrase.has_value())
			{
				return Fail("backup_passphrase_required", "the backup is encrypted and needs its passphrase");
			}

			const auto plaintext = Decrypt(document, *passphrase);
			if (!plaintext.has_value())
			{
				return std::unexpected(plaintext.error());
			}

			document = nlohmann::json::parse(*plaintext, nullptr, /*allow_exceptions=*/false);
			if (auto error = check_header(document); error.has_value())
			{
				return std::unexpected(std::move(*error));
			}
		}

		if (!document.contains("sections") || !document["sections"].is_object())
		{
			return Fail("backup_invalid", "the backup has no contents");
		}
		return document;
	}

	std::string_view ToString(SectionOutcome outcome)
	{
		switch (outcome)
		{
			using enum SectionOutcome;

		case Done:            return "done";
		case NotConfigured:   return "not_configured";
		case NotPresent:      return "not_present";
		case NeedsPassphrase: return "needs_passphrase";
		}
		return "unknown";
	}

	std::expected<std::vector<SectionReport>, BackupError> CheckRestore(const nlohmann::json& document, const StatePaths& paths, const RestoreOptions& options)
	{
		StagingArea staging;
		return StageRestore(document, paths, options, staging).transform([](RestoreResult&& result) { return std::move(result.Sections); });
	}

	std::expected<RestoreResult, BackupError> RestoreBackup(const nlohmann::json& document, const StatePaths& paths, const RestoreOptions& options)
	{
		StagingArea staging;
		auto result = StageRestore(document, paths, options, staging);
		if (!result.has_value())
		{
			return result;
		}

		const auto previous_state = CreatePreviousStateDirectory(StateDirectory(paths));
		if (!previous_state.has_value())
		{
			return Fail("restore_write_failed", previous_state.error());
		}
		result->PreviousState = *previous_state;

		if (const auto committed = Commit(staging, *previous_state); !committed.has_value())
		{
			return Fail("restore_write_failed", committed.error());
		}

		if (staging.Contains(SECTION_USERS))
		{
			// Sessions and access tokens belong to the replaced accounts. Without the
			// signing key, tokens that are already issued stop working too.
			for (const auto* file : { "sessions.json", "jwt-signing.key" })
			{
				std::error_code remove_ec;
				fs::remove(paths.AuthDirectory / file, remove_ec);
				if (remove_ec)
				{
					LogWarning(Channel::Main, [&] { return std::format("Restore: could not remove {}: {}", (paths.AuthDirectory / file).string(), remove_ec.message()); });
				}
			}
		}

		return result;
	}

	std::expected<void, BackupError> BackUpHistory(const StatePaths& paths, const fs::path& target)
	{
		if (!Exists(paths.HistoryDatabase))
		{
			return Fail("history_not_present", "there is no history database to back up");
		}

		const auto temp_file = fs::path{ target }.concat(".tmp");
		std::error_code ec;
		fs::remove(temp_file, ec);

		try
		{
			// VACUUM INTO writes one consistent file, including changes that are still in
			// the write-ahead log, while the application keeps recording.
			History::SqliteDb database(paths.HistoryDatabase.string());
			History::SqliteStmt snapshot(database, "VACUUM INTO ?1");
			snapshot.Bind(1, temp_file.string());
			snapshot.Step();
		}
		catch (const std::exception& ex)
		{
			fs::remove(temp_file, ec);
			return Fail("history_backup_failed", ex.what());
		}

		fs::rename(temp_file, target, ec);
		if (ec)
		{
			const auto reason = ec.message();
			fs::remove(temp_file, ec);
			return Fail("history_backup_failed", std::format("could not write {}: {}", target.string(), reason));
		}
		return {};
	}

	std::expected<void, BackupError> RestoreHistory(const fs::path& source, const StatePaths& paths)
	{
		if (paths.HistoryDatabase.empty())
		{
			return Fail("history_not_configured", "no history database is configured");
		}
		if (!Exists(source))
		{
			return Fail("history_invalid", std::format("{} does not exist", source.string()));
		}

		const auto staged = fs::path{ paths.HistoryDatabase }.concat(".restore");
		const auto discard_staged = [&staged]
		{
			for (const auto* suffix : { "", "-wal", "-shm", "-journal" })
			{
				std::error_code ignored;
				fs::remove(fs::path{ staged }.concat(suffix), ignored);
			}
		};

		discard_staged();
		std::error_code ec;
		fs::create_directories(paths.HistoryDatabase.parent_path(), ec);
		if (!fs::copy_file(source, staged, ec))
		{
			discard_staged();
			return Fail("restore_write_failed", std::format("could not copy {}: {}", source.string(), ec.message()));
		}

		if (const auto problem = FindHistoryProblem(staged); !problem.empty())
		{
			discard_staged();
			return Fail("history_invalid", problem);
		}

		if (Exists(paths.HistoryDatabase))
		{
			try
			{
				// Fold the write-ahead log into the old database, so that the copy we keep
				// is complete and no old log is left to be applied to the new one.
				History::SqliteDb previous(paths.HistoryDatabase.string());
				previous.Exec("PRAGMA wal_checkpoint(TRUNCATE);");
			}
			catch (const std::exception& ex)
			{
				LogWarning(Channel::Main, [&ex] { return std::format("Restore: the current history database could not be checked first: {}", ex.what()); });
			}

			fs::rename(paths.HistoryDatabase, fs::path{ paths.HistoryDatabase }.concat(".before-restore"), ec);
			if (ec)
			{
				const auto reason = ec.message();
				discard_staged();
				return Fail("restore_write_failed", std::format("could not keep the current history database: {}", reason));
			}
		}

		for (const auto* suffix : { "-wal", "-shm" })
		{
			fs::remove(fs::path{ paths.HistoryDatabase }.concat(suffix), ec);
		}

		fs::rename(staged, paths.HistoryDatabase, ec);
		if (ec)
		{
			const auto reason = ec.message();
			std::error_code undo_ec;
			fs::rename(fs::path{ paths.HistoryDatabase }.concat(".before-restore"), paths.HistoryDatabase, undo_ec);
			discard_staged();
			return Fail("restore_write_failed", std::format("could not replace the history database: {}", reason));
		}
		return {};
	}

}
// namespace AqualinkAutomate::Backup
