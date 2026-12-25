#include "platform/system_clock_sync.h"

namespace AqualinkAutomate::Platform
{

	std::optional<bool> IsSystemClockSynchronised()
	{
		// Not known here, so the app does not correct the clock of the panel.
		return std::nullopt;
	}

}
// namespace AqualinkAutomate::Platform
