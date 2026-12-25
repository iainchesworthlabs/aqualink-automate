#include <sys/syscall.h>
#include <sys/timex.h>
#include <unistd.h>

#include "platform/system_clock_sync.h"

namespace AqualinkAutomate::Platform
{

	std::optional<bool> IsSystemClockSynchronised()
	{
		// With no modes set, the call only reads the state that the kernel keeps. It uses the system
		// call directly, because the C library can use clock_adjtime, which containers can block.
		timex state{};
		const auto result = ::syscall(SYS_adjtimex, &state);
		if (result < 0)
		{
			return std::nullopt;
		}

		return (TIME_ERROR != result) && (0 == (state.status & STA_UNSYNC));
	}

}
// namespace AqualinkAutomate::Platform
