#include "serial_port.h"

#include <windows.h>

namespace HeaterBridge
{

	namespace
	{
		class WindowsSerialPort : public SerialPort
		{
		public:
			explicit WindowsSerialPort(HANDLE file) : m_File(file) {}
			~WindowsSerialPort() override { CloseHandle(m_File); }

			int Read(std::span<uint8_t> buffer) override
			{
				DWORD count = 0;
				return ReadFile(m_File, buffer.data(), static_cast<DWORD>(buffer.size()), &count, nullptr) ? static_cast<int>(count) : -1;
			}

			bool Write(std::span<const uint8_t> bytes) override
			{
				DWORD count = 0;
				return WriteFile(m_File, bytes.data(), static_cast<DWORD>(bytes.size()), &count, nullptr) && (bytes.size() == count);
			}

		private:
			HANDLE m_File;
		};
	}

	std::unique_ptr<SerialPort> SerialPort::Open(const std::string& name)
	{
		// The prefix is necessary from COM10 on.
		const HANDLE file = CreateFileA(("\\\\.\\" + name).c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING, 0, nullptr);
		if (INVALID_HANDLE_VALUE == file)
		{
			return nullptr;
		}

		DCB settings{};
		settings.DCBlength = sizeof(settings);
		settings.BaudRate = CBR_9600;
		settings.fBinary = TRUE;
		settings.ByteSize = 8;
		settings.Parity = NOPARITY;
		settings.StopBits = ONESTOPBIT;
		settings.fDtrControl = DTR_CONTROL_DISABLE;
		settings.fRtsControl = RTS_CONTROL_DISABLE;

		// A read returns with the bytes that are there, and waits 10 ms only when there are none.
		COMMTIMEOUTS timeouts{};
		timeouts.ReadIntervalTimeout = MAXDWORD;
		timeouts.ReadTotalTimeoutMultiplier = MAXDWORD;
		timeouts.ReadTotalTimeoutConstant = 10;
		timeouts.WriteTotalTimeoutConstant = 100;

		if (!SetCommState(file, &settings) || !SetCommTimeouts(file, &timeouts))
		{
			CloseHandle(file);
			return nullptr;
		}
		return std::make_unique<WindowsSerialPort>(file);
	}

}
// namespace HeaterBridge
