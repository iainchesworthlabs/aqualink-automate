#pragma once

#include <chrono>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>

#include <boost/asio/any_io_executor.hpp>
#include <boost/asio/steady_timer.hpp>
#include <boost/system/error_code.hpp>

#include "serial/serial_port.h"

namespace AqualinkAutomate::Serial
{

	//=========================================================================
	// SerialReconnector — reopens a serial port that closed after a failure.
	//
	// The port implementations close themselves on an unrecoverable error (a
	// network peer that disconnects, a USB adapter that is unplugged).  This
	// class notices the closed port, reopens it with exponential backoff and
	// re-applies the line settings.  It can also reconnect a port that is open
	// but receives nothing, because the program or adapter at the other end can
	// accept a connection and never pass on any data.  It runs on the port's executor, so it
	// shares the application's single thread, and it never blocks that thread
	// on a remote host.
	//=========================================================================
	class SerialReconnector : public std::enable_shared_from_this<SerialReconnector>
	{
	public:
		struct Timing
		{
			std::chrono::milliseconds check_interval{ 1000 };
			std::chrono::milliseconds initial_backoff{ 1000 };
			std::chrono::milliseconds maximum_backoff{ 30000 };

			// Reconnect an open port that has received nothing for this long.  A working
			// panel polls its bus continuously.  Not set: silence is accepted.
			std::optional<std::chrono::milliseconds> silence_timeout{};
		};

		SerialReconnector(const boost::asio::any_io_executor& executor, std::shared_ptr<SerialPort> serial_port, std::string device);
		SerialReconnector(const boost::asio::any_io_executor& executor, std::shared_ptr<SerialPort> serial_port, std::string device, Timing timing);

		SerialReconnector(const SerialReconnector&) = delete;
		SerialReconnector& operator=(const SerialReconnector&) = delete;
		SerialReconnector(SerialReconnector&&) = delete;
		SerialReconnector& operator=(SerialReconnector&&) = delete;

		/// Called after each successful reopening, when the port is ready to be read.
		void OnReopened(std::function<void()> callback);

		void Start();
		void Stop();

	private:
		void ScheduleCheck(std::chrono::milliseconds delay);
		void Check();
		void CheckForSilence();
		void OnOpened(boost::system::error_code ec);

	private:
		std::shared_ptr<SerialPort> m_SerialPort;
		std::string m_Device;
		Timing m_Timing;
		std::function<void()> m_ReopenedCallback;
		boost::asio::steady_timer m_Timer;

		bool m_Running{ false };
		std::uint32_t m_FailedAttempts{ 0 };
		bool m_Disconnected{ false };

		// Set from the first silence until data arrives, so that a panel that is switched
		// off is reported once and not at every reconnection.
		bool m_Silent{ false };
		std::chrono::steady_clock::time_point m_OpenedAt{};
		std::chrono::milliseconds m_Backoff;
	};

}
// namespace AqualinkAutomate::Serial
