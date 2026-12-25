#pragma once

#include <optional>

#include "http/server/server_types.h"

namespace AqualinkAutomate::Kernel { class DataHub; }
namespace AqualinkAutomate::Scheduling { struct Schedule; }

namespace AqualinkAutomate::HTTP
{

	// D14 anti-escalation: the saving subject must be entitled to the action the schedule
	// performs. Returns a 403 response on denial, or nullopt to proceed. A null DataHub or an
	// auth-off posture makes this a no-op. See scheduling/schedule_authorization.h.
	std::optional<HTTP::Response> AuthorizeScheduleSave(const HTTP::Request& req, const Scheduling::Schedule& schedule, const Kernel::DataHub* data_hub);

}
// namespace AqualinkAutomate::HTTP
