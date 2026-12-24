#pragma once

#include <nlohmann/json.hpp>

#include "kernel/command_tracker.h"

namespace AqualinkAutomate::Kernel
{
	// The one JSON shape of a tracked command, shared by GET /api/equipment/commands/{command_id}
	// and the CommandOutcome WebSocket event. Times are Unix epoch seconds; null = not reached.

	void to_json(nlohmann::json& j, const TrackedCommand& command);

}
// namespace AqualinkAutomate::Kernel
