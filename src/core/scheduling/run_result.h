#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

#include <nlohmann/json.hpp>

#include "interfaces/icommanddispatcher.h"

namespace AqualinkAutomate::Scheduling
{

	// What happened the last time a schedule came due. "Accepted" means a
	// controller took the command; it does NOT mean the equipment changed state.
	enum class RunStatus : std::uint8_t
	{
		Accepted,    // accepted    a controller accepted the command
		Retrying,    // retrying    every capable controller was busy; still trying
		Busy,        // busy        the controllers stayed busy for the whole retry window
		Suppressed,  // suppressed  the panel was in service or time-out mode
		Superseded,  // superseded  a later command for the same equipment came due during the retry window
		Missed,      // missed      a one-off schedule was too late to run (the app was not running)
		Skipped,     // skipped     a condition was not met, or its reading was not available (see the reason)
		Failed,      // failed      the command was refused (see the reason)
	};

	std::string_view RunStatusToString(RunStatus status);
	std::optional<RunStatus> RunStatusFromString(std::string_view text);

	// Stable snake_case code for a refused command, e.g. "device_not_found".
	std::string_view CommandResultToReason(Interfaces::ICommandDispatcher::CommandResult result);

	struct RunResult
	{
		RunStatus status{ RunStatus::Accepted };
		std::int64_t at{ 0 };     // unix seconds (UTC) at which the status was set
		std::string reason;       // set only for Skipped and Failed
		std::size_t action{ 0 };  // scenes: the action (from 1) the status is about; 0 = the whole schedule

		friend bool operator==(const RunResult&, const RunResult&) = default;
	};

	nlohmann::json ToJson(const RunResult& result);

	// Tolerant: anything malformed reads as "no result recorded".
	std::optional<RunResult> RunResultFromJson(const nlohmann::json& json);

}
// namespace AqualinkAutomate::Scheduling
