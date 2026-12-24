#pragma once

#include <memory>

#include <boost/asio/io_context.hpp>
#include <boost/system/error_code.hpp>

#include "options/options_settings.h"
#include "serial/serial_port.h"

namespace AqualinkAutomate::Serial
{

	// Open the configured port and set it up. Runs `io_context`, which must be the one of the
	// port, until the port is open or the attempt fails: some seconds for a host that does
	// not answer. SerialPort::LastOpenError() has the reason of a failure.
	bool Initialise(boost::asio::io_context& io_context, Options::Settings& settings, const std::shared_ptr<Serial::SerialPort>& serial_port);

	// Apply the RS-485 line settings (9600 8N1, no flow control) to an open port.
	void ConfigureLine(Serial::SerialPort& serial_port, boost::system::error_code& ec);

}
// namespace AqualinkAutomate::Serial
