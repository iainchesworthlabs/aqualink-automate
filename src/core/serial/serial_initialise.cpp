#include <format>

#include <boost/system/error_code.hpp>

#include "logging/logging.h"
#include "options/options_serial_options.h"
#include "serial/controller_line_settings.h"
#include "serial/serial_initialise.h"

using namespace AqualinkAutomate;
using namespace AqualinkAutomate::Logging;
using namespace AqualinkAutomate::Profiling;

namespace AqualinkAutomate::Serial
{

	void ConfigureLine(Serial::SerialPort& serial_port, boost::system::error_code& ec)
	{
		if (ApplyControllerLineSettings(serial_port, ec); ec)
		{
			LogWarning(Channel::Serial, std::format("Failed to set up the serial line: {}", ec.message()));
		}
	}

	bool Initialise(boost::asio::io_context& io_context, Options::Settings& settings, const std::shared_ptr<Serial::SerialPort>& serial_port)
	{
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("Serial::Initialise", std::source_location::current());

		auto serial_settings_result = settings.Get<Options::Serial::SerialSettings>();
		if (!serial_settings_result)
		{
			LogWarning(Channel::Serial, "Serial settings not found");
			return false;
		}

		const auto& serial_settings = serial_settings_result.value().get();

		if (nullptr == serial_port)
		{
			LogWarning(Channel::Serial, "Attempted to configure a serial port object that has not been created");
			return false;
		}

		if (serial_port->is_open())
		{
			LogDebug(Channel::Serial, "Attempted to initialise an already open serial port device");
			return true;
		}

		boost::system::error_code ec;

		{
			auto open_zone = Factory::ProfilingUnitFactory::Instance().CreateZone("Serial::Initialise -> open_port", std::source_location::current());

			const auto& device = serial_settings.UsingRemoteSerialPort() ? serial_settings.remote_serial_port : serial_settings.serial_port;
			LogDebug(Channel::Serial, std::format("Attempting to open serial port: {}", device));

			bool finished = false;
			serial_port->async_open(device, [&ec, &finished](const boost::system::error_code& open_ec)
				{
					ec = open_ec;
					finished = true;
				});
			while (!finished && (0 < io_context.run_one()))
			{
			}
			// run_one() stops the context when it has no more work.
			io_context.restart();

			if (ec)
			{
				LogError(Channel::Serial, std::format("Failed to open serial port '{}': {}", device, ec.message()));
				return false;
			}
		}

		auto config_zone = Factory::ProfilingUnitFactory::Instance().CreateZone("Serial::Initialise -> configure_options", std::source_location::current());

		LogDebug(Channel::Serial, std::format("Configuring serial port device: {}", serial_settings.serial_port));

		if (ConfigureLine(*serial_port, ec); ec)
		{
			return false;
		}

		return serial_port->is_open();
	}

}
// namespace AqualinkAutomate::Serial
