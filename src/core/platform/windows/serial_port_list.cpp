#include <algorithm>
#include <array>

#include <windows.h>

#include "serial/serial_port_list.h"

namespace AqualinkAutomate::Serial
{

	std::vector<SerialPortInfo> ListSerialPorts()
	{
		std::vector<SerialPortInfo> ports;

		// Windows keeps the ports that exist now here: device name -> port name.
		HKEY key{ nullptr };
		if (ERROR_SUCCESS != ::RegOpenKeyExA(HKEY_LOCAL_MACHINE, "HARDWARE\\DEVICEMAP\\SERIALCOMM", 0, KEY_READ, &key))
		{
			return ports;
		}

		for (DWORD index = 0; ; ++index)
		{
			std::array<char, 256> device{};
			std::array<char, 256> port{};
			auto device_length = static_cast<DWORD>(device.size());
			// One less, so that the text always has a terminator.
			auto port_bytes = static_cast<DWORD>(port.size() - 1);
			DWORD type{ 0 };

			const auto result = ::RegEnumValueA(key, index, device.data(), &device_length, nullptr, &type, reinterpret_cast<BYTE*>(port.data()), &port_bytes);
			if (ERROR_NO_MORE_ITEMS == result)
			{
				break;
			}
			if (ERROR_SUCCESS == result && REG_SZ == type)
			{
				ports.push_back({ .Name = port.data(), .Description = device.data() });
			}
			else if (ERROR_SUCCESS != result && ERROR_MORE_DATA != result)
			{
				break;
			}
		}
		::RegCloseKey(key);

		std::ranges::sort(ports, {}, &SerialPortInfo::Name);
		return ports;
	}

}
// namespace AqualinkAutomate::Serial
