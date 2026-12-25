#include <Windows.h>

#include "serial/port_types/physical_serial_port_impl.h"

namespace AqualinkAutomate::Serial::PortTypes
{

	bool PhysicalSerialPortImpl::IsReadReady(boost::system::error_code& ec)
	{
		// Reads wait for the first byte (see set_read_timeout), so ask how many are waiting.
		// The call fails when the device has gone.
		DWORD line_errors{ 0 };
		COMSTAT status{};
		if (!::ClearCommError(m_SerialPort.native_handle(), &line_errors, &status))
		{
			ec = boost::system::error_code(static_cast<int>(::GetLastError()), boost::system::system_category());
			return false;
		}

		ec = {};
		return status.cbInQue > 0;
	}

}
// namespace AqualinkAutomate::Serial::PortTypes
