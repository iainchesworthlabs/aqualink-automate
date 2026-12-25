#pragma once

#include <string>
#include <vector>

namespace AqualinkAutomate::Serial
{

	struct SerialPortInfo
	{
		std::string Name;          // What --serial-port takes. A stable name where the OS has one.
		std::string Description;   // For a person, such as the name of the adapter. Can be empty.
	};

	// The serial ports of this computer, sorted by name. Does not open them.
	std::vector<SerialPortInfo> ListSerialPorts();

}
// namespace AqualinkAutomate::Serial
