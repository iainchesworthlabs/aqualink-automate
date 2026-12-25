#pragma once

#include <chrono>
#include <optional>

namespace AqualinkAutomate::Kernel
{

	// The date and time that the pool controller shows, and the local time of this app when the
	// controller sent it. The controller has no time zone, so both are local times without one.
	// The controller sends whole minutes, so the local time is also cut to the minute.
	struct PanelClockReading
	{
		std::chrono::local_time<std::chrono::minutes> PanelTime;
		std::chrono::local_time<std::chrono::minutes> LocalTime;
		std::chrono::system_clock::time_point ReadAt;

		// Positive when the clock of the controller is ahead. A difference of one minute has no
		// meaning, because the two clocks do not start a new minute at the same moment.
		std::chrono::minutes Difference() const { return PanelTime - LocalTime; }
	};

	// The local time of this app, cut to the minute, in the form that the controller uses.
	std::optional<std::chrono::local_time<std::chrono::minutes>> ToLocalMinute(std::chrono::system_clock::time_point time);

}
// namespace AqualinkAutomate::Kernel
