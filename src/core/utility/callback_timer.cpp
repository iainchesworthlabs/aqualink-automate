#include <cstdint>
#include <optional>
#include <utility>

#include <boost/asio/steady_timer.hpp>
#include <boost/system/error_code.hpp>

#include "utility/callback_timer.h"

namespace AqualinkAutomate::Utility
{

	struct CallbackTimer::State : std::enable_shared_from_this<CallbackTimer::State>
	{
		State(const boost::asio::any_io_executor& executor, std::function<void()> callback)
			: m_Timer(executor)
			, m_Callback(std::move(callback))
		{
		}

		void Wait(std::chrono::steady_clock::duration delay)
		{
			m_Timer.expires_after(delay);
			m_Timer.async_wait([weak_state = weak_from_this(), schedule = m_Schedule](const boost::system::error_code& ec)
				{
					// A wait that has expired can no longer be cancelled, so the schedule
					// number identifies one that was stopped or replaced in the meantime.
					auto state = weak_state.lock();
					if (ec || !state || (schedule != state->m_Schedule))
					{
						return;
					}

					state->m_Callback();

					if (state->m_Interval && (schedule == state->m_Schedule))
					{
						state->Wait(*state->m_Interval);
					}
				});
		}

		void Stop()
		{
			++m_Schedule;
			m_Interval.reset();
			m_Timer.cancel();
		}

		boost::asio::steady_timer m_Timer;
		std::function<void()> m_Callback;
		std::optional<std::chrono::steady_clock::duration> m_Interval;
		std::uint64_t m_Schedule{ 0 };
	};

	CallbackTimer::CallbackTimer(const boost::asio::any_io_executor& executor, std::function<void()> callback)
		: m_State(std::make_shared<State>(executor, std::move(callback)))
	{
	}

	CallbackTimer::~CallbackTimer()
	{
		m_State->Stop();
	}

	void CallbackTimer::StartOnce(std::chrono::steady_clock::duration delay)
	{
		m_State->Stop();
		m_State->Wait(delay);
	}

	void CallbackTimer::StartRepeating(std::chrono::steady_clock::duration interval)
	{
		m_State->Stop();
		m_State->m_Interval = interval;
		m_State->Wait(interval);
	}

	void CallbackTimer::Stop()
	{
		m_State->Stop();
	}

}
// namespace AqualinkAutomate::Utility
