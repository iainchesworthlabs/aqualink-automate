#include "platform/thread_cpu_time.h"

namespace AqualinkAutomate::Platform
{

	std::optional<std::chrono::microseconds> ThreadCpuTime() noexcept
	{
		// GetThreadTimes counts in steps of about 15 ms, which is too coarse for one message.
		return std::nullopt;
	}

}
// namespace AqualinkAutomate::Platform
