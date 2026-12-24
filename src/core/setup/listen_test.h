#pragma once

#include <chrono>
#include <cstdint>
#include <string>
#include <string_view>

#include "interfaces/iserialportimpl.h"

namespace AqualinkAutomate::Setup
{

	struct ConnectionSettings
	{
		std::string SerialPort{};         // A port of this computer...
		std::string RemoteSerialPort{};   // ...or the host:port of a serial server, which wins.
		bool Rfc2217{ true };             // For a serial server: RFC2217 or a plain TCP socket.

		bool operator==(const ConnectionSettings&) const = default;
	};

	enum class ListenOutcome
	{
		Messages,      // Messages of a pool controller arrived.
		Unreadable,    // Data arrived, but no correct message: wrong wiring or wrong device.
		Silent,        // The port opened, but nothing arrived.
		OpenFailed
	};

	std::string_view ToString(ListenOutcome outcome);

	struct ListenTestResult
	{
		ListenOutcome Outcome{ ListenOutcome::OpenFailed };
		std::string Detail{};             // Why the port did not open.
		std::uint64_t BytesReceived{ 0 };
		std::uint64_t MessagesReceived{ 0 };
	};

	// Listen for pool controller messages on an open port, until there are enough of
	// them to be sure or `duration` is over. Only reads: nothing is written to the port.
	ListenTestResult Listen(Interfaces::ISerialPortImpl& port, std::chrono::milliseconds duration);

	// Open the connection, listen, and close it again. Blocks, so do not call it on the
	// kernel thread. The message generators must be registered.
	ListenTestResult RunListenTest(const ConnectionSettings& connection, std::chrono::milliseconds duration);

}
// namespace AqualinkAutomate::Setup
