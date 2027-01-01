#include <atomic>
#include <cstdint>

#include <tracy/Tracy.hpp>
#include <client/TracyProfiler.hpp>

#include "profiling/tracy_session.h"

namespace AqualinkAutomate::Profiling
{

	namespace
	{
		// Written only by the thread of the main loop.  The client exists while this is true.
		constinit bool client_exists{ false };

		// Tracy keeps data for each thread, and a restart makes the data of the other
		// threads invalid.  A thread that used an earlier session thus stays out of the
		// later ones.  The thread of the main loop gets new data at each start.
		constinit thread_local std::uint32_t thread_session{ 0 };
	}
	// unnamed namespace

	void TracySession::Start()
	{
		if (!client_exists)
		{
			tracy::StartupProfiler();
			client_exists = true;
			thread_session = s_Session.fetch_add(1) + 1;
		}

		s_IsOn.store(true);
	}

	void TracySession::Stop()
	{
		s_IsOn.store(false);
	}

	bool TracySession::FinishStop()
	{
		if (!client_exists)
		{
			return true;
		}

		if (IsOn() || (s_UseCount.load() != 0))
		{
			return false;
		}

		tracy::ShutdownProfiler();
		client_exists = false;
		return true;
	}

	bool TracySession::Use::Acquire() noexcept
	{
		const auto session = s_Session.load();
		if (thread_session == 0)
		{
			thread_session = session;
		}
		else if (thread_session != session)
		{
			return false;
		}

		// Count first and look again, so that FinishStop() cannot miss this use.
		s_UseCount.fetch_add(1);
		if (!s_IsOn.load())
		{
			s_UseCount.fetch_sub(1);
			return false;
		}

		return true;
	}

}
// namespace AqualinkAutomate::Profiling
