#pragma once

#include <chrono>
#include <cstdint>
#include <memory>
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
	// re-applies the line settings.  It runs on the port's executor, so it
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
		};

		SerialReconnector(const boost::asio::any_io_executor& executor, std::shared_ptr<SerialPort> serial_port, std::string device);
		SerialReconnector(const boost::asio::any_io_executor& executor, std::shared_ptr<SerialPort> serial_port, std::string device, Timing timing);

		SerialReconnector(const SerialReconnector&) = delete;
		SerialReconnector& operator=(const SerialReconnector&) = delete;
		SerialReconnector(SerialReconnector&&) = delete;
		SerialReconnector& operator=(SerialReconnector&&) = delete;

		void Start();
		void Stop();

	private:
		void ScheduleCheck(std::chrono::milliseconds delay);
		void Check();
		void OnOpened(boost::system::error_code ec);

	private:
		std::shared_ptr<SerialPort> m_SerialPort;
		std::string m_Device;
		Timing m_Timing;
		boost::asio::steady_timer m_Timer;

		bool m_Running{ false };
		std::uint32_t m_FailedAttempts{ 0 };
		bool m_Disconnected{ false };
		std::chrono::milliseconds m_Backoff;
	};

}
// namespace AqualinkAutomate::Serial
