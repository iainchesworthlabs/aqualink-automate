#include <Windows.h>

#include "serial/port_types/physical_serial_port_impl.h"

namespace AqualinkAutomate::Serial::PortTypes
{

    void PhysicalSerialPortImpl::set_read_timeout(std::chrono::milliseconds timeout, boost::system::error_code& ec)
    {
        auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("PhysicalSerialPortImpl::set_read_timeout", std::source_location::current());

        auto native_handle = m_SerialPort.native_handle();
        auto timeout_ms = static_cast<unsigned long>(timeout.count());

        COMMTIMEOUTS timeouts{};

        if (timeout_ms == 0)
        {
            // The COMMTIMEOUTS special case for "return what is available, or wait for the
            // first byte".  It needs a limit, after which the read returns zero bytes
            // without an error and is simply repeated.
            constexpr DWORD LONGEST_WAIT_MS{ 60000 };
            timeouts.ReadIntervalTimeout = MAXDWORD;
            timeouts.ReadTotalTimeoutMultiplier = MAXDWORD;
            timeouts.ReadTotalTimeoutConstant = LONGEST_WAIT_MS;
        }
        else
        {
            timeouts.ReadIntervalTimeout = 0;
            timeouts.ReadTotalTimeoutMultiplier = 0;
            timeouts.ReadTotalTimeoutConstant = static_cast<DWORD>(timeout_ms);
        }

        timeouts.WriteTotalTimeoutMultiplier = 0;
        timeouts.WriteTotalTimeoutConstant = 0;

        if (!SetCommTimeouts(native_handle, &timeouts))
        {
            ec = boost::system::error_code(static_cast<int>(GetLastError()), boost::system::system_category());
        }
        else
        {
            ec = {};
        }
    }

}
// namespace AqualinkAutomate::Serial::PortTypes
