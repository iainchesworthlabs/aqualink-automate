#include "serial/port_types/physical_serial_port_impl.h"

namespace AqualinkAutomate::Serial::PortTypes
{

	bool PhysicalSerialPortImpl::IsReadReady(boost::system::error_code& ec)
	{
		// The COMMTIMEOUTS set by set_read_timeout(0) already make an idle synchronous read
		// return zero bytes without an error, so there is nothing to check first.
		ec = {};
		return true;
	}

}
// namespace AqualinkAutomate::Serial::PortTypes
