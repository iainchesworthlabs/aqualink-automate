#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <string>

namespace HeaterBridge
{

	// A serial port at 9600 baud, 8 data bits, no parity, as the AquaLink panel uses it.
	class SerialPort
	{
	public:
		// Nothing when the port cannot be opened.
		static std::unique_ptr<SerialPort> Open(const std::string& name);

		virtual ~SerialPort() = default;

		// Waits about 10 ms at most, and returns the number of bytes. Negative: the port is gone.
		virtual int Read(std::span<uint8_t> buffer) = 0;
		virtual bool Write(std::span<const uint8_t> bytes) = 0;
	};

}
// namespace HeaterBridge
