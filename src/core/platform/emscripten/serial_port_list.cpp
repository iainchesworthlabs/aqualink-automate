#include "serial/serial_port_list.h"

namespace AqualinkAutomate::Serial
{

	// The demo has a simulated pool only: it does not look for real serial ports.
	std::vector<SerialPortInfo> ListSerialPorts()
	{
		return {};
	}

}
// namespace AqualinkAutomate::Serial
