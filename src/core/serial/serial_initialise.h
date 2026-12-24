#pragma once

#include <memory>

#include <boost/system/error_code.hpp>

#include "options/options_settings.h"
#include "serial/serial_port.h"

namespace AqualinkAutomate::Serial
{

	bool Initialise(Options::Settings& settings, const std::shared_ptr<Serial::SerialPort>& serial_port);

	// Apply the RS-485 line settings (9600 8N1, no flow control) to an open port.
	void ConfigureLine(Serial::SerialPort& serial_port, boost::system::error_code& ec);

}
// namespace AqualinkAutomate::Serial
