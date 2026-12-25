#include <algorithm>
#include <chrono>
#include <ctime>
#include <iterator>
#include <span>
#include <utility>

#include <boost/asio/error.hpp>

#include "platform/safe_ctime.h"
#include "simulator/simulated_serial_port_impl.h"

namespace AqualinkAutomate::Simulator
{

	namespace
	{
		// The time from one message to the next: about that of a real bus, or much less while the
		// application works through the menus, which takes minutes on a real panel.
		constexpr std::chrono::milliseconds MESSAGE_INTERVAL{ 25 };
		constexpr std::chrono::milliseconds BUSY_MESSAGE_INTERVAL{ 0 };

		std::tm LocalTimeNow()
		{
			std::tm local_time{};
			(void)Platform::SafeLocalTime(local_time, std::time(nullptr));
			return local_time;
		}
	}
	// unnamed namespace

	SimulatedSerialPortImpl::SimulatedSerialPortImpl(const boost::asio::any_io_executor& executor) :
		m_Panel(&LocalTimeNow),
		m_Timer(executor, [this] { DeliverNextMessage(); })
	{
	}

	void SimulatedSerialPortImpl::open(const std::string& device)
	{
		boost::system::error_code ec;
		open(device, ec);
	}

	void SimulatedSerialPortImpl::open([[maybe_unused]] const std::string& device, boost::system::error_code& ec)
	{
		m_IsOpen = true;
		ec.clear();
	}

	bool SimulatedSerialPortImpl::is_open() const
	{
		return m_IsOpen;
	}

	void SimulatedSerialPortImpl::cancel()
	{
		boost::system::error_code ec;
		cancel(ec);
	}

	void SimulatedSerialPortImpl::cancel(boost::system::error_code& ec)
	{
		ec.clear();
		m_Timer.Stop();
		if (auto handler = std::exchange(m_ReadHandler, nullptr); handler)
		{
			handler(boost::asio::error::operation_aborted, 0);
		}
	}

	void SimulatedSerialPortImpl::close()
	{
		boost::system::error_code ec;
		close(ec);
	}

	void SimulatedSerialPortImpl::close(boost::system::error_code& ec)
	{
		m_IsOpen = false;
		m_Unread.clear();
		cancel(ec);
	}

	// There is no line, so there are no line settings to apply.
	void SimulatedSerialPortImpl::set_baud_rate(std::uint32_t, boost::system::error_code& ec) { ec.clear(); }
	void SimulatedSerialPortImpl::set_character_size(std::uint8_t, boost::system::error_code& ec) { ec.clear(); }
	void SimulatedSerialPortImpl::set_flow_control(Serial::FlowControl, boost::system::error_code& ec) { ec.clear(); }
	void SimulatedSerialPortImpl::set_parity(Serial::Parity, boost::system::error_code& ec) { ec.clear(); }
	void SimulatedSerialPortImpl::set_stop_bits(Serial::StopBits, boost::system::error_code& ec) { ec.clear(); }
	void SimulatedSerialPortImpl::set_read_timeout(std::chrono::milliseconds, boost::system::error_code& ec) { ec.clear(); }

	std::size_t SimulatedSerialPortImpl::read_some(const boost::asio::mutable_buffer& buffer)
	{
		boost::system::error_code ec;
		return read_some(buffer, ec);
	}

	std::size_t SimulatedSerialPortImpl::read_some(const boost::asio::mutable_buffer& buffer, boost::system::error_code& ec)
	{
		if (!m_IsOpen)
		{
			ec = boost::asio::error::bad_descriptor;
			return 0;
		}
		if (m_Unread.empty())
		{
			ec = boost::asio::error::would_block;
			return 0;
		}

		ec.clear();
		const auto size = std::min(buffer.size(), m_Unread.size());
		const auto end = std::next(m_Unread.begin(), static_cast<std::ptrdiff_t>(size));
		std::copy(m_Unread.begin(), end, static_cast<std::uint8_t*>(buffer.data()));
		m_Unread.erase(m_Unread.begin(), end);
		return size;
	}

	void SimulatedSerialPortImpl::async_read_some(const boost::asio::mutable_buffer& buffer, ReadHandler handler)
	{
		m_ReadBuffer = buffer;
		m_ReadHandler = std::move(handler);

		const bool is_busy = m_Panel.IsBusy(SimulatedPanel::Clock::now());
		m_Timer.StartOnce(is_busy ? BUSY_MESSAGE_INTERVAL : MESSAGE_INTERVAL);
	}

	void SimulatedSerialPortImpl::DeliverNextMessage()
	{
		if (m_Unread.empty())
		{
			const auto message = m_Panel.NextMessage(SimulatedPanel::Clock::now());
			m_Unread.assign(message.begin(), message.end());
		}

		boost::system::error_code ec;
		const auto size = read_some(m_ReadBuffer, ec);
		if (auto handler = std::exchange(m_ReadHandler, nullptr); handler)
		{
			handler(ec, size);
		}
	}

	std::size_t SimulatedSerialPortImpl::write_some(const boost::asio::const_buffer& buffer)
	{
		boost::system::error_code ec;
		return write_some(buffer, ec);
	}

	std::size_t SimulatedSerialPortImpl::write_some(const boost::asio::const_buffer& buffer, boost::system::error_code& ec)
	{
		if (!m_IsOpen)
		{
			ec = boost::asio::error::bad_descriptor;
			return 0;
		}

		ec.clear();
		m_Panel.OnReply({ static_cast<const std::uint8_t*>(buffer.data()), buffer.size() }, SimulatedPanel::Clock::now());
		return buffer.size();
	}

}
// namespace AqualinkAutomate::Simulator
