#pragma once

#include <atomic>
#include <cstdint>

namespace AqualinkAutomate::Profiling
{

	// Starts and stops the Tracy client while the application runs.
	//
	// The client has no threads, no open port and no data until Start().  After a stop it
	// has none again.  Tracy frees all its data when it shuts down, so nothing may use the
	// client at that moment: each use holds a Use object, and the shutdown waits for them.
	class TracySession
	{
	public:
		// Call these three only from the thread that runs the main loop.
		static void Start();
		static void Stop();

		// Completes a Stop() when no event uses the client.  Call it between two event
		// handlers, when the thread has no open zone.  Returns true if the client is down.
		static bool FinishStop();

		static bool IsOn() noexcept
		{
			return s_IsOn.load(std::memory_order_relaxed);
		}

		// A different number for each time that the client starts.
		static std::uint32_t Id() noexcept
		{
			return s_Session.load();
		}

		// Permission to use the Tracy client for the lifetime of the object.
		class Use
		{
		public:
			Use() noexcept
			{
				if (IsOn())
				{
					m_IsHeld = Acquire();
				}
			}

			~Use()
			{
				if (m_IsHeld)
				{
					s_UseCount.fetch_sub(1);
				}
			}

			Use(const Use&) = delete;
			Use& operator=(const Use&) = delete;
			Use(Use&&) = delete;
			Use& operator=(Use&&) = delete;

			explicit operator bool() const noexcept
			{
				return m_IsHeld;
			}

		private:
			static bool Acquire() noexcept;

			bool m_IsHeld{ false };
		};

	private:
		static inline constinit std::atomic<bool> s_IsOn{ false };
		static inline constinit std::atomic<int> s_UseCount{ 0 };
		static inline constinit std::atomic<std::uint32_t> s_Session{ 0 };
	};

}
// namespace AqualinkAutomate::Profiling
