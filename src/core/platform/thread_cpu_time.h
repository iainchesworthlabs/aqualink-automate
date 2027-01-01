#pragma once

#include <chrono>
#include <optional>

namespace AqualinkAutomate::Platform
{

	/// Processor time that the calling thread has used.
	/// Compare two readings with the elapsed time: a large difference means that the thread waited
	/// or that the machine did not run it.
	/// @return No value where the system has no clock that is precise enough (Windows, the browser).
	std::optional<std::chrono::microseconds> ThreadCpuTime() noexcept;

}
// namespace AqualinkAutomate::Platform
