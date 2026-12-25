#pragma once

#include <cstddef>
#include <cstdint>
#include <deque>
#include <string>

#include <boost/asio/any_io_executor.hpp>
#include <boost/asio/buffer.hpp>
#include <boost/system/error_code.hpp>

#include "interfaces/iserialportimpl.h"
#include "simulator/simulated_panel.h"
#include "utility/callback_timer.h"

namespace AqualinkAutomate::Simulator
{

	/// A serial port with a simulated controller at the other end, for the browser demo and for
	/// trying the application without a pool.  It never opens a device.
	class SimulatedSerialPortImpl : public Interfaces::ISerialPortImpl
	{
	public:
		explicit SimulatedSerialPortImpl(const boost::asio::any_io_executor& executor);

		void open(const std::string& device) override;
		void open(const std::string& device, boost::system::error_code& ec) override;
		bool is_open() const override;
		void cancel() override;
		void cancel(boost::system::error_code& ec) override;
		void close() override;
		void close(boost::system::error_code& ec) override;

		void set_baud_rate(std::uint32_t rate, boost::system::error_code& ec) override;
		void set_character_size(std::uint8_t bits, boost::system::error_code& ec) override;
		void set_flow_control(Serial::FlowControl fc, boost::system::error_code& ec) override;
		void set_parity(Serial::Parity p, boost::system::error_code& ec) override;
		void set_stop_bits(Serial::StopBits sb, boost::system::error_code& ec) override;
		void set_read_timeout(std::chrono::milliseconds timeout, boost::system::error_code& ec) override;

		std::size_t read_some(const boost::asio::mutable_buffer& buffer) override;
		std::size_t read_some(const boost::asio::mutable_buffer& buffer, boost::system::error_code& ec) override;
		void async_read_some(const boost::asio::mutable_buffer& buffer, ReadHandler handler) override;
		std::size_t write_some(const boost::asio::const_buffer& buffer) override;
		std::size_t write_some(const boost::asio::const_buffer& buffer, boost::system::error_code& ec) override;

	private:
		void DeliverNextMessage();

		SimulatedPanel m_Panel;
		std::deque<std::uint8_t> m_Unread;
		bool m_IsOpen{ false };
		boost::asio::mutable_buffer m_ReadBuffer;
		ReadHandler m_ReadHandler;
		Utility::CallbackTimer m_Timer;
	};

}
// namespace AqualinkAutomate::Simulator
