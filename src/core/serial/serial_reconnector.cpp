#include <algorithm>
#include <format>
#include <source_location>
#include <utility>

#include "logging/logging.h"
#include "profiling/factories/profiling_unit_factory.h"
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

	void SerialReconnector::OnReopened(std::function<void()> callback)
	{
		m_ReopenedCallback = std::move(callback);
	}

	void SerialReconnector::Start()
	{
		if (!m_Running)
		{
			m_Running = true;
			m_OpenedAt = std::chrono::steady_clock::now();
			m_SerialPort->ReportConnected(m_SerialPort->is_open());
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
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("SerialReconnector::Check", std::source_location::current());

		if (m_SerialPort->is_open())
		{
			// A port that is closed here is reopened at the next check, after the protocol
			// task has discarded what it held for the old connection.
			CheckForSilence();
			ScheduleCheck(m_Timing.check_interval);
			return;
		}

		if (!m_Disconnected)
		{
			m_Disconnected = true;
			if (!m_Silent)
			{
				m_SerialPort->ReportConnected(false);
				LogWarning(Channel::Serial, [this] { return std::format("Serial connection '{}' was lost; reconnecting", m_Device); });
			}
		}

		m_SerialPort->async_open(m_Device, [weak_self = weak_from_this()](const boost::system::error_code& ec)
			{
				if (auto self = weak_self.lock(); self && self->m_Running)
				{
					self->OnOpened(ec);
				}
			});
	}

	void SerialReconnector::CheckForSilence()
	{
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("SerialReconnector::CheckForSilence", std::source_location::current());

		if (!m_Timing.silence_timeout)
		{
			return;
		}

		const auto last_received = m_SerialPort->LastReceived().value_or(std::chrono::steady_clock::time_point::min());
		if (m_Silent && (last_received > m_OpenedAt))
		{
			m_Silent = false;
			LogInfo(Channel::Serial, [this] { return std::format("Receiving data from '{}' again", m_Device); });
		}

		if ((std::chrono::steady_clock::now() - std::max(last_received, m_OpenedAt)) < *m_Timing.silence_timeout)
		{
			return;
		}

		if (!m_Silent)
		{
			m_Silent = true;
			LogWarning(Channel::Serial, [this] { return std::format("No data received from '{}' for {} seconds; reconnecting until data arrives",
				m_Device, std::chrono::duration_cast<std::chrono::seconds>(*m_Timing.silence_timeout).count()); });
		}

		boost::system::error_code ignored;
		m_SerialPort->close(ignored);
	}

	void SerialReconnector::OnOpened(boost::system::error_code ec)
	{
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("SerialReconnector::OnOpened", std::source_location::current());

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
			m_OpenedAt = std::chrono::steady_clock::now();
			m_SerialPort->ReportConnected(true);
			if (!m_Silent || (m_FailedAttempts > 0))
			{
				LogInfo(Channel::Serial, [this] { return std::format("Serial connection '{}' restored after {} failed attempt(s)", m_Device, m_FailedAttempts); });
			}
			m_Disconnected = false;
			m_FailedAttempts = 0;
			m_Backoff = m_Timing.initial_backoff;
			ScheduleCheck(m_Timing.check_interval);
			if (m_ReopenedCallback)
			{
				m_ReopenedCallback();
			}
			return;
		}

		m_SerialPort->ReportConnected(false);
		++m_FailedAttempts;
		LogWarning(Channel::Serial, [this, &ec] { return std::format("Could not reconnect to '{}' (attempt {}): {}; next attempt in {} ms",
			m_Device, m_FailedAttempts, ec.message(), m_Backoff.count()); });

		ScheduleCheck(m_Backoff);
		m_Backoff = std::min(m_Backoff * 2, m_Timing.maximum_backoff);
	}

}
// namespace AqualinkAutomate::Serial
