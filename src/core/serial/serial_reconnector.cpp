#include <algorithm>
#include <format>
#include <utility>

#include "logging/logging.h"
#include "serial/serial_initialise.h"
#include "serial/serial_reconnector.h"

using namespace AqualinkAutomate::Logging;

namespace AqualinkAutomate::Serial
{

	SerialReconnector::SerialReconnector(const boost::asio::any_io_executor& executor, std::shared_ptr<SerialPort> serial_port, std::string device) :
		SerialReconnector(executor, std::move(serial_port), std::move(device), Timing{})
	{
	}

	SerialReconnector::SerialReconnector(const boost::asio::any_io_executor& executor, std::shared_ptr<SerialPort> serial_port, std::string device, Timing timing) :
		m_SerialPort(std::move(serial_port)),
		m_Device(std::move(device)),
		m_Timing(timing),
		m_Timer(executor),
		m_Backoff(timing.initial_backoff)
	{
	}

	void SerialReconnector::Start()
	{
		if (!m_Running)
		{
			m_Running = true;
			ScheduleCheck(m_Timing.check_interval);
		}
	}

	void SerialReconnector::Stop()
	{
		m_Running = false;
		m_Timer.cancel();
	}

	void SerialReconnector::ScheduleCheck(std::chrono::milliseconds delay)
	{
		m_Timer.expires_after(delay);
		m_Timer.async_wait([weak_self = weak_from_this()](const boost::system::error_code& ec)
			{
				if (auto self = weak_self.lock(); self && !ec && self->m_Running)
				{
					self->Check();
				}
			});
	}

	void SerialReconnector::Check()
	{
		if (m_SerialPort->is_open())
		{
			ScheduleCheck(m_Timing.check_interval);
			return;
		}

		if (!m_Disconnected)
		{
			m_Disconnected = true;
			LogWarning(Channel::Serial, [this] { return std::format("Serial connection '{}' was lost; reconnecting", m_Device); });
		}

		m_SerialPort->async_open(m_Device, [weak_self = weak_from_this()](const boost::system::error_code& ec)
			{
				if (auto self = weak_self.lock(); self && self->m_Running)
				{
					self->OnOpened(ec);
				}
			});
	}

	void SerialReconnector::OnOpened(boost::system::error_code ec)
	{
		if (!ec)
		{
			if (ConfigureLine(*m_SerialPort, ec); ec)
			{
				// A port with the wrong line settings would only deliver noise.
				boost::system::error_code ignored;
				m_SerialPort->close(ignored);
			}
		}

		if (!ec)
		{
			LogInfo(Channel::Serial, [this] { return std::format("Serial connection '{}' restored after {} failed attempt(s)", m_Device, m_FailedAttempts); });
			m_Disconnected = false;
			m_FailedAttempts = 0;
			m_Backoff = m_Timing.initial_backoff;
			ScheduleCheck(m_Timing.check_interval);
			return;
		}

		++m_FailedAttempts;
		LogWarning(Channel::Serial, [this, &ec] { return std::format("Could not reconnect to '{}' (attempt {}): {}; next attempt in {} ms",
			m_Device, m_FailedAttempts, ec.message(), m_Backoff.count()); });

		ScheduleCheck(m_Backoff);
		m_Backoff = std::min(m_Backoff * 2, m_Timing.maximum_backoff);
	}

}
// namespace AqualinkAutomate::Serial
