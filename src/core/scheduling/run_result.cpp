#include <array>
#include <utility>

#include "scheduling/run_result.h"

namespace AqualinkAutomate::Scheduling
{
	namespace
	{
		constexpr std::array<std::pair<RunStatus, std::string_view>, 10> RUN_STATUS_NAMES
		{ {
			{ RunStatus::Accepted, "accepted" },
			{ RunStatus::Applied, "applied" },
			{ RunStatus::Unconfirmed, "unconfirmed" },
			{ RunStatus::Retrying, "retrying" },
			{ RunStatus::Busy, "busy" },
			{ RunStatus::Suppressed, "suppressed" },
			{ RunStatus::Superseded, "superseded" },
			{ RunStatus::Missed, "missed" },
			{ RunStatus::Skipped, "skipped" },
			{ RunStatus::Failed, "failed" },
		} };
	}
	// unnamed namespace

	std::string_view RunStatusToString(RunStatus status)
	{
		for (const auto& [value, name] : RUN_STATUS_NAMES)
		{
			if (value == status) { return name; }
		}
		return "failed";
	}

	std::optional<RunStatus> RunStatusFromString(std::string_view text)
	{
		for (const auto& [value, name] : RUN_STATUS_NAMES)
		{
			if (name == text) { return value; }
		}
		return std::nullopt;
	}

	std::string_view CommandResultToReason(Interfaces::ICommandDispatcher::CommandResult result)
	{
		using enum Interfaces::ICommandDispatcher::CommandResult;

		switch (result)
		{
		case Success:              return "";
		case DeviceNotFound:       return "device_not_found";
		case NoSerialAdapter:      return "no_controller";
		case UnknownEquipmentType: return "unknown_equipment_type";
		case InvalidValue:         return "invalid_value";
		case Busy:                 return "busy";
		case AmbiguousName:        return "ambiguous_name";
		}
		return "unknown";
	}

	nlohmann::json ToJson(const RunResult& result)
	{
		nlohmann::json json{
			{ "status", std::string{ RunStatusToString(result.status) } },
			{ "at", result.at },
		};
		if (!result.reason.empty())
		{
			json["reason"] = result.reason;
		}
		if (0 != result.action)
		{
			json["action"] = result.action;
		}
		return json;
	}

	std::optional<RunResult> RunResultFromJson(const nlohmann::json& json)
	{
		if (!json.is_object()
			|| !json.contains("status") || !json["status"].is_string()
			|| !json.contains("at") || !json["at"].is_number_integer())
		{
			return std::nullopt;
		}

		const auto status = RunStatusFromString(json["status"].get<std::string>());
		if (!status.has_value())
		{
			return std::nullopt;
		}

		RunResult result{ .status = *status, .at = json["at"].get<std::int64_t>(), .reason = {}, .action = 0 };
		if (json.contains("reason") && json["reason"].is_string())
		{
			result.reason = json["reason"].get<std::string>();
		}
		if (json.contains("action") && json["action"].is_number_unsigned())
		{
			result.action = json["action"].get<std::size_t>();
		}
		return result;
	}

}
// namespace AqualinkAutomate::Scheduling
