#include <cerrno>

#include <poll.h>

#include "serial/port_types/physical_serial_port_impl.h"

namespace AqualinkAutomate::Serial::PortTypes
{

	bool PhysicalSerialPortImpl::IsReadReady(boost::system::error_code& ec)
	{
		// With VMIN = VTIME = 0 (see set_read_timeout) an idle tty read returns zero bytes,
		// which Asio reports as end-of-file.  Asking first keeps "idle" distinct from a real
		// hang-up, which poll() reports as ready and the read then reports as an error.
		pollfd descriptor{ .fd = m_SerialPort.native_handle(), .events = POLLIN, .revents = 0 };

		ec = {};
		const int result = ::poll(&descriptor, 1, 0);

		if ((result < 0) && (EINTR != errno))
		{
			ec = boost::system::error_code(errno, boost::system::system_category());
		}

		return result > 0;
	}

}
// namespace AqualinkAutomate::Serial::PortTypes
