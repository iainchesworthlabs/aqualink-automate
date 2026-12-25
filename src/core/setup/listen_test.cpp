#include <array>
#include <cstddef>
#include <memory>
#include <thread>

#include <boost/asio/buffer.hpp>
#include <boost/asio/io_context.hpp>
#include <boost/circular_buffer.hpp>

#include "protocol/message_generator_registry.h"
#include "protocol/protocol_handler_constants.h"
#include "serial/controller_line_settings.h"
#include "serial/port_types/network_serial_port_impl.h"
#include "serial/port_types/physical_serial_port_impl.h"
#include "setup/listen_test.h"

namespace AqualinkAutomate::Setup
{

	namespace
	{
		// One message can be noise that happens to look right.
		constexpr std::uint64_t ENOUGH_MESSAGES{ 20 };
		constexpr std::chrono::milliseconds READ_INTERVAL{ 20 };

		std::uint64_t CountMessages(boost::circular_buffer<std::uint8_t>& buffer)
		{
			std::uint64_t messages{ 0 };
			for (auto size_before = buffer.size() + 1; !buffer.empty() && (buffer.size() < size_before);)
			{
				size_before = buffer.size();
				// The generators read whole messages as contiguous memory.
				buffer.linearize();
				if (Protocol::MessageGeneratorRegistry::Instance().GenerateMessage(buffer).has_value())
				{
					++messages;
				}
			}
			return messages;
		}
	}
	// unnamed namespace

	std::string_view ToString(ListenOutcome outcome)
	{
		using enum ListenOutcome;
		switch (outcome)
		{
		case Messages:   return "messages";
		case Unreadable: return "unreadable";
		case Silent:     return "silent";
		case OpenFailed: return "open_failed";
		}
		return "open_failed";
	}

	ListenTestResult Listen(Interfaces::ISerialPortImpl& port, std::chrono::milliseconds duration)
	{
		ListenTestResult result{ .Outcome = ListenOutcome::Silent };
		boost::circular_buffer<std::uint8_t> buffer{ Protocol::Constants::SERIAL_CIRCULAR_BUFFER_SIZE };
		std::array<std::uint8_t, 512> chunk{};

		const auto end = std::chrono::steady_clock::now() + duration;
		while ((std::chrono::steady_clock::now() < end) && (result.MessagesReceived < ENOUGH_MESSAGES))
		{
			boost::system::error_code ec;
			const auto received = port.read_some(boost::asio::buffer(chunk), ec);
			if (0 == received)
			{
				// An idle port answers with zero bytes or with an error, depending on the
				// type. Only a port that closed cannot recover.
				if (!port.is_open())
				{
					break;
				}
				std::this_thread::sleep_for(READ_INTERVAL);
				continue;
			}

			result.BytesReceived += received;
			buffer.insert(buffer.end(), chunk.begin(), chunk.begin() + static_cast<std::ptrdiff_t>(received));
			result.MessagesReceived += CountMessages(buffer);
		}

		if (0 < result.MessagesReceived)
		{
			result.Outcome = ListenOutcome::Messages;
		}
		else if (0 < result.BytesReceived)
		{
			result.Outcome = ListenOutcome::Unreadable;
		}
		return result;
	}

	ListenTestResult RunListenTest(const ConnectionSettings& connection, std::chrono::milliseconds duration)
	{
		boost::asio::io_context io_context;
		boost::system::error_code ec;
		std::unique_ptr<Interfaces::ISerialPortImpl> port;

		const bool is_network = !connection.RemoteSerialPort.empty();
		if (is_network)
		{
			port = std::make_unique<Serial::PortTypes::NetworkSerialPortImpl>(io_context.get_executor(), connection.Rfc2217);
		}
		else
		{
			port = std::make_unique<Serial::PortTypes::PhysicalSerialPortImpl>(io_context.get_executor());
		}

		// async_open() gives up in seconds when a host does not answer.
		port->async_open(is_network ? connection.RemoteSerialPort : connection.SerialPort, [&ec](const boost::system::error_code& open_ec) { ec = open_ec; });
		io_context.run();

		if (!ec)
		{
			Serial::ApplyControllerLineSettings(*port, ec);
		}
		if (ec)
		{
			return { .Outcome = ListenOutcome::OpenFailed, .Detail = ec.message() };
		}

		return Listen(*port, duration);
	}

}
// namespace AqualinkAutomate::Setup
