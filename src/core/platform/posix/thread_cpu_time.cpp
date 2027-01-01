#include <ctime>

#include "platform/thread_cpu_time.h"

namespace AqualinkAutomate::Platform
{

	std::optional<std::chrono::microseconds> ThreadCpuTime() noexcept
	{
		timespec now{};
		if (0 != clock_gettime(CLOCK_THREAD_CPUTIME_ID, &now))
		{
			return std::nullopt;
		}
		return std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::seconds{ now.tv_sec } + std::chrono::nanoseconds{ now.tv_nsec });
	}

}
// namespace AqualinkAutomate::Platform
