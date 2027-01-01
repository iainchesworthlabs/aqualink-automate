#include "platform/thread_cpu_time.h"

namespace AqualinkAutomate::Platform
{

	std::optional<std::chrono::microseconds> ThreadCpuTime() noexcept
	{
		// The browser has no clock for the processor time of a thread.
		return std::nullopt;
	}

}
// namespace AqualinkAutomate::Platform
