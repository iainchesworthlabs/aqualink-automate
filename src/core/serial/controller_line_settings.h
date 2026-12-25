#pragma once

#include <cstdint>

#include <boost/system/error_code.hpp>

#include "serial/serial_port_enums.h"

namespace AqualinkAutomate::Serial
{

	inline constexpr std::uint32_t CONTROLLER_BAUD_RATE{ 9600 };

	// Set up an open port for the RS-485 bus of a pool controller: 9600 baud, 8N1, no
	// flow control. Stops at the first setting that fails.
	template<typename PORT>
	void ApplyControllerLineSettings(PORT& port, boost::system::error_code& ec)
	{
		port.set_baud_rate(CONTROLLER_BAUD_RATE, ec);
		if (!ec) { port.set_parity(Parity::None, ec); }
		if (!ec) { port.set_character_size(8, ec); }
		if (!ec) { port.set_stop_bits(StopBits::One, ec); }
		if (!ec) { port.set_flow_control(FlowControl::None, ec); }
	}

}
// namespace AqualinkAutomate::Serial
