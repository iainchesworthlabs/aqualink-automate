#include <algorithm>
#include <filesystem>
#include <system_error>

#include "serial/serial_port_list.h"

namespace AqualinkAutomate::Serial
{

	std::vector<SerialPortInfo> ListSerialPorts()
	{
		std::vector<SerialPortInfo> ports;
		std::error_code ec;

		// The cu.* names, because opening a tty.* name waits for a modem carrier signal.
		for (const auto& entry : std::filesystem::directory_iterator("/dev", ec))
		{
			if (entry.path().filename().string().starts_with("cu."))
			{
				ports.push_back({ .Name = entry.path().string(), .Description = {} });
			}
		}

		std::ranges::sort(ports, {}, &SerialPortInfo::Name);
		return ports;
	}

}
// namespace AqualinkAutomate::Serial
