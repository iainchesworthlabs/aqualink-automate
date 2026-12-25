#pragma once

#include <optional>

namespace AqualinkAutomate::Platform
{

	// Does a time service (NTP, for example) keep the clock of this computer correct? Returns
	// std::nullopt when the operating system does not tell this.
	std::optional<bool> IsSystemClockSynchronised();

}
// namespace AqualinkAutomate::Platform
