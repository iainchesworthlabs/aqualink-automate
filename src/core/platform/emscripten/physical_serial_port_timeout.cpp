#include "serial/port_types/physical_serial_port_impl.h"

namespace AqualinkAutomate::Serial::PortTypes
{

	// A page has no serial devices that termios can reach.
	void PhysicalSerialPortImpl::set_read_timeout(std::chrono::milliseconds /* timeout */, boost::system::error_code& ec)
	{
		ec = boost::asio::error::operation_not_supported;
	}

}
// namespace AqualinkAutomate::Serial::PortTypes
