#pragma once

#include <cstdio>
#include <cstdlib>
#include <source_location>
#include <thread>

namespace AqualinkAutomate::Utility
{

	/// Debug check for objects that are used on one thread only, without locks.
	///
	/// The checker belongs to the thread that creates it. Check() stops the program when it
	/// is called on any other thread, because the access is a data race. A worker thread must
	/// post its result to the io_context instead (see OffloadPool). In release builds Check()
	/// does nothing.
	class ThreadChecker
	{
	public:
		[[nodiscard]] bool IsOwnerThread() const noexcept
		{
			return std::this_thread::get_id() == m_Owner;
		}

		void Check([[maybe_unused]] const std::source_location& location = std::source_location::current()) const noexcept
		{
#ifndef NDEBUG
			if (!IsOwnerThread())
			{
				std::fprintf(stderr, "Single-thread object used on a different thread: %s (%s:%u)\n",
					location.function_name(), location.file_name(), static_cast<unsigned int>(location.line()));
				std::abort();
			}
#endif
		}

	private:
		std::thread::id m_Owner{ std::this_thread::get_id() };
	};

}
// namespace AqualinkAutomate::Utility
