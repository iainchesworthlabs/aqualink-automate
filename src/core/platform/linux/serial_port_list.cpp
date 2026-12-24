#include <algorithm>
#include <array>
#include <filesystem>
#include <set>
#include <string_view>
#include <system_error>

#include "serial/serial_port_list.h"

namespace AqualinkAutomate::Serial
{

	std::vector<SerialPortInfo> ListSerialPorts()
	{
		namespace fs = std::filesystem;
		using std::string_view_literals::operator""sv;

		std::vector<SerialPortInfo> ports;
		std::set<fs::path> listed_devices;
		std::error_code ec;

		// These links stay the same when adapters are plugged in in another order.
		for (const auto& entry : fs::directory_iterator("/dev/serial/by-id", ec))
		{
			std::error_code link_ec;
			const auto device = fs::canonical(entry.path(), link_ec);
			if (!link_ec && listed_devices.insert(device).second)
			{
				ports.push_back({ .Name = entry.path().string(), .Description = device.string() });
			}
		}

		// USB adapters, and the serial ports of a Raspberry Pi. The ttyS* names are left
		// out: Linux makes them also for ports that the computer does not have.
		constexpr std::array PREFIXES{ "ttyUSB"sv, "ttyACM"sv, "ttyAMA"sv };
		for (const auto& entry : fs::directory_iterator("/dev", ec))
		{
			const auto name = entry.path().filename().string();
			if (std::ranges::any_of(PREFIXES, [&name](std::string_view prefix) { return name.starts_with(prefix); }) && listed_devices.insert(entry.path()).second)
			{
				ports.push_back({ .Name = entry.path().string(), .Description = {} });
			}
		}

		std::ranges::sort(ports, {}, &SerialPortInfo::Name);
		return ports;
	}

}
// namespace AqualinkAutomate::Serial
