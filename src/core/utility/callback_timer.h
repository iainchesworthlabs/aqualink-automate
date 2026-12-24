#pragma once

#include <chrono>
#include <functional>
#include <memory>

#include <boost/asio/any_io_executor.hpp>

namespace AqualinkAutomate::Utility
{

	/// Runs a callback from the io_context, once or at a fixed interval.
	///
	/// The callback never runs after Stop() returns or after the timer is destroyed, even
	/// if the wait had already expired, so it may capture the object that owns the timer.
	/// The callback may stop, restart or destroy the timer.
	class CallbackTimer
	{
	public:
		CallbackTimer(const boost::asio::any_io_executor& executor, std::function<void()> callback);
		~CallbackTimer();

		CallbackTimer(const CallbackTimer&) = delete;
		CallbackTimer& operator=(const CallbackTimer&) = delete;
		CallbackTimer(CallbackTimer&&) = delete;
		CallbackTimer& operator=(CallbackTimer&&) = delete;

		/// Run the callback once after the delay.  Replaces any earlier schedule.
		void StartOnce(std::chrono::steady_clock::duration delay);

		/// Run the callback at every interval.  Replaces any earlier schedule.
		void StartRepeating(std::chrono::steady_clock::duration interval);

		void Stop();

	private:
		struct State;
		std::shared_ptr<State> m_State;
	};

}
// namespace AqualinkAutomate::Utility
