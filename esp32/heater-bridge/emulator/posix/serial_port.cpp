#include "serial_port.h"

#include <fcntl.h>
#include <poll.h>
#include <termios.h>
#include <unistd.h>

namespace HeaterBridge
{

	namespace
	{
		class PosixSerialPort : public SerialPort
		{
		public:
			explicit PosixSerialPort(int file) : m_File(file) {}
			~PosixSerialPort() override { close(m_File); }

			int Read(std::span<uint8_t> buffer) override
			{
				pollfd input{ m_File, POLLIN, 0 };
				if (0 >= poll(&input, 1, 10))
				{
					return 0;
				}
				const auto count = read(m_File, buffer.data(), buffer.size());
				return (0 < count) ? static_cast<int>(count) : -1;
			}

			bool Write(std::span<const uint8_t> bytes) override
			{
				return static_cast<ssize_t>(bytes.size()) == write(m_File, bytes.data(), bytes.size());
			}

		private:
			int m_File;
		};
	}

	std::unique_ptr<SerialPort> SerialPort::Open(const std::string& name)
	{
		const int file = open(name.c_str(), O_RDWR | O_NOCTTY);
		if (0 > file)
		{
			return nullptr;
		}

		termios settings{};
		if (0 != tcgetattr(file, &settings))
		{
			close(file);
			return nullptr;
		}
		cfmakeraw(&settings);
		cfsetspeed(&settings, B9600);
		settings.c_cflag |= CLOCAL | CREAD;
		tcsetattr(file, TCSANOW, &settings);
		return std::make_unique<PosixSerialPort>(file);
	}

}
// namespace HeaterBridge
