#include <chrono>
#include <cstdint>
#include <filesystem>
#include <format>
#include <fstream>
#include <string_view>
#include <system_error>
#include <utility>

#include "backup/pending_restore.h"
#include "logging/logging.h"
#include "utility/atomic_file.h"

using namespace AqualinkAutomate::Logging;

namespace AqualinkAutomate::Backup
{

	namespace
	{
		namespace fs = std::filesystem;

		constexpr std::string_view PENDING_FILE{ "pending-restore.json" };
		constexpr std::string_view RESULT_FILE{ "last-restore.json" };

		std::int64_t UnixNow()
		{
			return std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch()).count();
		}

		// Null when the file does not exist; a discarded value when it is not JSON.
		nlohmann::json ReadJson(const StatePaths& paths, std::string_view name)
		{
			if (paths.AuthDirectory.empty())
			{
				return nullptr;
			}

			std::ifstream in(paths.AuthDirectory / name, std::ios::binary);
			return in.is_open() ? nlohmann::json::parse(in, nullptr, /*allow_exceptions=*/false) : nlohmann::json(nullptr);
		}

		bool IsPendingRestore(const nlohmann::json& pending)
		{
			return pending.is_object() && pending.contains("backup") && pending["backup"].is_object()
				&& pending["backup"].contains("sections") && pending["backup"]["sections"].is_object()
				&& pending.contains("keep_schedules_enabled") && pending["keep_schedules_enabled"].is_boolean();
		}
	}
	// unnamed namespace

	std::expected<void, BackupError> SavePendingRestore(const nlohmann::json& document, const StatePaths& paths, const RestoreOptions& options)
	{
		if (paths.AuthDirectory.empty())
		{
			return std::unexpected(BackupError{ "restore_no_state", "there is no authentication directory to keep the backup in" });
		}

		const auto sections = CheckRestore(document, paths, options);
		if (!sections.has_value())
		{
			return std::unexpected(sections.error());
		}

		const nlohmann::json pending{
			{ "requested_unix", UnixNow() },
			{ "keep_schedules_enabled", options.KeepSchedulesEnabled },
			{ "sections", SectionsToJson(*sections) },
			{ "backup", document }
		};

		return Utility::WriteFileAtomically(paths.AuthDirectory / PENDING_FILE, pending.dump(), Utility::FileAccess::OwnerOnly)
			.transform_error([](const std::string& reason) { return BackupError{ "restore_write_failed", reason }; });
	}

	std::expected<bool, BackupError> CancelPendingRestore(const StatePaths& paths)
	{
		if (paths.AuthDirectory.empty())
		{
			return false;
		}

		std::error_code ec;
		const bool removed = fs::remove(paths.AuthDirectory / PENDING_FILE, ec);
		if (ec)
		{
			return std::unexpected(BackupError{ "restore_write_failed", std::format("the pending restore could not be removed: {}", ec.message()) });
		}
		return removed;
	}

	void ApplyPendingRestore(const StatePaths& paths)
	{
		const auto pending = ReadJson(paths, PENDING_FILE);
		if (pending.is_null())
		{
			return;
		}

		nlohmann::json report{ { "applied_unix", UnixNow() } };

		const auto result = IsPendingRestore(pending)
			? RestoreBackup(pending["backup"], paths, { .KeepSchedulesEnabled = pending["keep_schedules_enabled"].get<bool>() })
			: std::unexpected(BackupError{ "backup_invalid", "the pending restore cannot be read" });

		if (result.has_value())
		{
			report["success"] = true;
			report["sections"] = SectionsToJson(result->Sections);
			report["previous_state"] = result->PreviousState.string();
			report["configuration_copy"] = result->ConfigurationCopy.string();
			LogInfo(Channel::Main, [&result] { return std::format("Restore: the backup was applied; the previous files are in {}", result->PreviousState.string()); });
		}
		else
		{
			report["success"] = false;
			report["code"] = result.error().Code;
			report["error"] = result.error().Message;
			report["params"] = { { "detail", result.error().Message } };
			LogError(Channel::Main, [&result] { return std::format("Restore: the backup was not applied, and nothing was changed: {}", result.error().Message); });
		}

		if (const auto written = Utility::WriteFileAtomically(paths.AuthDirectory / RESULT_FILE, report.dump(), Utility::FileAccess::OwnerOnly); !written.has_value())
		{
			LogWarning(Channel::Main, [&written] { return std::format("Restore: the result could not be saved: {}", written.error()); });
		}

		// Last, so that an interruption repeats the restore instead of leaving it half done.
		if (const auto removed = CancelPendingRestore(paths); !removed.has_value())
		{
			LogError(Channel::Main, [&removed] { return std::format("Restore: {}; it will be applied again at the next start", removed.error().Message); });
		}
	}

	nlohmann::json DescribePendingRestore(const StatePaths& paths)
	{
		const auto pending = ReadJson(paths, PENDING_FILE);
		if (!IsPendingRestore(pending))
		{
			return nullptr;
		}

		const auto& backup = pending["backup"];
		return {
			{ "requested_unix", pending.value("requested_unix", nlohmann::json(nullptr)) },
			{ "keep_schedules_enabled", pending["keep_schedules_enabled"] },
			{ "sections", pending.value("sections", nlohmann::json::array()) },
			{ "created_unix", backup.value("created_unix", nlohmann::json(nullptr)) },
			{ "application_version", backup.value("application_version", nlohmann::json(nullptr)) }
		};
	}

	nlohmann::json DescribeLastRestore(const StatePaths& paths)
	{
		auto report = ReadJson(paths, RESULT_FILE);
		return report.is_object() ? report : nlohmann::json(nullptr);
	}

	nlohmann::json SectionsToJson(const std::vector<SectionReport>& sections)
	{
		nlohmann::json list = nlohmann::json::array();
		for (const auto& section : sections)
		{
			list.push_back({ { "name", section.Name }, { "outcome", ToString(section.Outcome) } });
		}
		return list;
	}

}
// namespace AqualinkAutomate::Backup
