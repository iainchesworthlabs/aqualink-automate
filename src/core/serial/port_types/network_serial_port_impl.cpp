#include <chrono>
#include <cstdint>
#include <memory>
#include <span>
#include <utility>
#include <vector>

#include <boost/asio/basic_socket.hpp>
#include <boost/asio/connect.hpp>
#include <boost/asio/error.hpp>
#include <boost/asio/ip/tcp.hpp>
#include <boost/asio/steady_timer.hpp>
#include <boost/asio/write.hpp>

#include "logging/logging.h"
#include "platform/tcp_keep_alive.h"
#include "serial/port_types/network_serial_port_impl.h"
#include "serial/rfc2217/rfc2217_protocol_handler.h"
#include "utility/endpoint_parser.h"

using namespace AqualinkAutomate::Logging;
using namespace AqualinkAutomate::Profiling;

namespace AqualinkAutomate::Serial::PortTypes
{

	namespace
	{
		constexpr std::chrono::seconds CONNECT_TIMEOUT{ 10 };
	}

	NetworkSerialPortImpl::NetworkSerialPortImpl(boost::asio::any_io_executor executor, bool use_rfc2217) :
		m_Executor(std::move(executor)),
		m_Socket(m_Executor),
		m_UseRfc2217(use_rfc2217),
		m_ProtocolHandler(CreateProtocolHandler()),
		m_ProfilingDomain(std::move(Factory::ProfilerFactory::Instance().Get()->CreateDomain("NetworkSerialPortImpl")))
	{
		LogTrace(Channel::Serial, std::format("NetworkSerialPortImpl created (transport: {})", m_UseRfc2217 ? "RFC2217" : "raw TCP"));
	}

	NetworkSerialPortImpl::NetworkSerialPortImpl(boost::asio::any_io_executor executor, const std::string& endpoint_name, bool use_rfc2217) :
		NetworkSerialPortImpl(std::move(executor), use_rfc2217)
	{
		LogDebug(Channel::Serial, std::format("NetworkSerialPortImpl created with endpoint: {}", endpoint_name));
		open(endpoint_name);
	}

	NetworkSerialPortImpl::NetworkSerialPortImpl(boost::asio::any_io_executor executor, const std::string& endpoint_name, boost::system::error_code& ec, bool use_rfc2217) :
		NetworkSerialPortImpl(std::move(executor), use_rfc2217)
	{
		LogDebug(Channel::Serial, std::format("NetworkSerialPortImpl created with endpoint: {}", endpoint_name));
		open(endpoint_name, ec);
	}

	NetworkSerialPortImpl::~NetworkSerialPortImpl()
	{
		// close() logs (std::format can throw), shuts the protocol handler down and
		// tears the socket down; the trace log can throw too. A destructor must not
		// let any of that escape (cpp:S1048), so the whole teardown is guarded.
		// close() is qualified so the call is unambiguously this class' close during
		// destruction (a derived override would not run here anyway).
		try
		{
			LogTrace(Channel::Serial, "NetworkSerialPortImpl destructor called");
			boost::system::error_code ec;
			NetworkSerialPortImpl::close(ec);
		}
		catch (...)   // NOSONAR(cpp:S1181) — destructor boundary: nothing may escape a dtor (S1048)
		{
			// Swallow — nothing may escape a destructor.
		}
	}

	std::unique_ptr<Serial::RFC2217::ProtocolHandler> NetworkSerialPortImpl::CreateProtocolHandler()
	{
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("NetworkSerialPortImpl::CreateProtocolHandler", std::source_location::current());

		if (!m_UseRfc2217)
		{
			// Raw TCP (--rawtcp / --no-rfc2217): no telnet/RFC2217 handler. With no
			// handler the read path applies no IAC filtering and open() sends no
			// option negotiation -- the socket is a transparent byte pipe.
			LogInfo(Channel::Serial, "Raw TCP transport selected; not installing an RFC2217 protocol handler");
			return nullptr;
		}

		LogTrace(Channel::Serial, "Creating RFC2217 protocol handler");
		return std::make_unique<Serial::RFC2217::ProtocolHandler>();
	}

	void NetworkSerialPortImpl::open(const std::string& endpoint_name)
	{
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("NetworkSerialPortImpl::open", std::source_location::current());

		boost::system::error_code ec;

		open(endpoint_name, ec);
		if (ec)
		{
			LogFatal(Channel::Serial, std::format("Failed to open network serial port '{}': {}", endpoint_name, ec.message()));
			throw boost::system::system_error(ec);
		}
	}

	void NetworkSerialPortImpl::open(const std::string& endpoint_name, boost::system::error_code& ec)
	{
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("NetworkSerialPortImpl::open", std::source_location::current());

		LogInfo(Channel::Serial, std::format("Opening network serial port: {}", endpoint_name));

		ec = {};

		if (is_open())
		{
			LogWarning(Channel::Serial, std::format("Attempted to open already open network serial port: {}", endpoint_name));
			ec = boost::asio::error::already_open;
		}
		else if (auto [host, service] = Utility::ParseEndpoint(endpoint_name); host.empty() || service.empty())
		{
			LogWarning(Channel::Serial, std::format("Invalid endpoint format: {}", endpoint_name));
			ec = boost::asio::error::invalid_argument;
		}
		else
		{
			auto resolve_zone = Factory::ProfilingUnitFactory::Instance().CreateZone("NetworkSerialPortImpl::open -> resolve", std::source_location::current());

			LogDebug(Channel::Serial, std::format("Resolving endpoint: {}:{}", host, service));
			boost::asio::ip::tcp::resolver resolver(m_Executor);

			auto results = resolver.resolve(host, service, ec);
			if (ec)
			{
				LogWarning(Channel::Serial, std::format("Failed to resolve endpoint '{}:{}': {}", host, service, ec.message()));
			}
			else
			{
				auto connect_zone = Factory::ProfilingUnitFactory::Instance().CreateZone("NetworkSerialPortImpl::open -> connect", std::source_location::current());

				boost::asio::connect(m_Socket, results, ec);
				if (ec)
				{
					LogWarning(Channel::Serial, std::format("Failed to connect to '{}:{}': {}", host, service, ec.message()));
				}
				else
				{
					InitialiseConnectedSocket(endpoint_name, ec);
				}
			}
		}
	}

	struct NetworkSerialPortImpl::PendingOpen
	{
		PendingOpen(NetworkSerialPortImpl& port, const boost::asio::any_io_executor& executor, std::string endpoint, OpenHandler open_handler) :
			owner(&port),
			endpoint_name(std::move(endpoint)),
			handler(std::move(open_handler)),
			resolver(executor),
			socket(executor),
			deadline(executor)
		{
		}

		NetworkSerialPortImpl* owner;
		std::string endpoint_name;
		OpenHandler handler;
		boost::asio::ip::tcp::resolver resolver;
		boost::asio::ip::tcp::socket socket;
		boost::asio::steady_timer deadline;
	};

	void NetworkSerialPortImpl::async_open(const std::string& endpoint_name, OpenHandler handler)
	{
		if (is_open() || m_PendingOpen)
		{
			handler(boost::asio::error::already_open);
			return;
		}

		const auto [host, service] = Utility::ParseEndpoint(endpoint_name);
		if (host.empty() || service.empty())
		{
			handler(boost::asio::error::invalid_argument);
			return;
		}

		LogDebug(Channel::Serial, std::format("Connecting to network serial port: {}", endpoint_name));

		auto pending = std::make_shared<PendingOpen>(*this, m_Executor, endpoint_name, std::move(handler));
		m_PendingOpen = pending;

		// One deadline covers name resolution and connection, so an unreachable host is
		// reported in seconds rather than after the operating system's own timeout.
		pending->deadline.expires_after(CONNECT_TIMEOUT);
		pending->deadline.async_wait([pending](const boost::system::error_code& ec)
			{
				if (!ec && (nullptr != pending->owner))
				{
					pending->owner->FinishOpen(pending, boost::asio::error::timed_out);
				}
			});

		pending->resolver.async_resolve(host, service,
			[pending](const boost::system::error_code& resolve_ec, const boost::asio::ip::tcp::resolver::results_type& results)
			{
				if (nullptr == pending->owner)
				{
					return;
				}

				if (resolve_ec)
				{
					pending->owner->FinishOpen(pending, resolve_ec);
					return;
				}

				boost::asio::async_connect(pending->socket, results,
					[pending](const boost::system::error_code& connect_ec, const boost::asio::ip::tcp::endpoint&)
					{
						if (nullptr != pending->owner)
						{
							pending->owner->FinishOpen(pending, connect_ec);
						}
					});
			});
	}

	void NetworkSerialPortImpl::FinishOpen(const std::shared_ptr<PendingOpen>& pending, boost::system::error_code ec)
	{
		if (!ec)
		{
			m_Socket = std::move(pending->socket);
		}

		AbandonPendingOpen();

		if (!ec)
		{
			InitialiseConnectedSocket(pending->endpoint_name, ec);
		}

		pending->handler(ec);
	}

	void NetworkSerialPortImpl::AbandonPendingOpen()
	{
		if (auto pending = std::exchange(m_PendingOpen, nullptr); pending)
		{
			pending->owner = nullptr;

			boost::system::error_code ignored;
			pending->resolver.cancel();
			pending->socket.close(ignored);
			pending->deadline.cancel();
		}
	}

	void NetworkSerialPortImpl::InitialiseConnectedSocket(const std::string& endpoint_name, boost::system::error_code& ec)
	{
		auto init_zone = Factory::ProfilingUnitFactory::Instance().CreateZone("NetworkSerialPortImpl::open -> initialise_protocol", std::source_location::current());

		m_EndpointName = endpoint_name;
		m_IsOpen = true;
		m_IsHalfPairSent = false;

		// Set socket to non-blocking so read_some returns would_block
		// instead of blocking the application when no data is available
		m_Socket.non_blocking(true, ec);
		if (ec)
		{
			LogWarning(Channel::Serial, std::format("Failed to set non-blocking mode on '{}': {}", endpoint_name, ec.message()));
			m_IsOpen = false;
			m_Socket.close();
			return;
		}

		// Disable Nagle's algorithm — serial-over-TCP messages are small
		// and latency-sensitive; buffering them defeats the purpose.
		boost::asio::ip::tcp::no_delay no_delay_opt(true);
		m_Socket.set_option(no_delay_opt, ec);
		if (ec)
		{
			LogWarning(Channel::Serial, std::format("Failed to set TCP_NODELAY on '{}': {}", endpoint_name, ec.message()));
			ec = {};
		}

		// The bus can be silent for long periods, so without keep-alive probes a peer that
		// lost power (and never closed the connection) would look like an idle bus for ever.
		Platform::EnableTcpKeepAlive(m_Socket.native_handle(), ec);
		if (ec)
		{
			LogWarning(Channel::Serial, std::format("Failed to enable TCP keep-alive on '{}': {}", endpoint_name, ec.message()));
			ec = {};
		}

		LogInfo(Channel::Serial, std::format("Successfully connected to network serial port: {}", endpoint_name));

		if (m_ProtocolHandler)
		{
			LogDebug(Channel::Serial, "Initializing RFC2217 protocol handler");
			m_ProtocolHandler->Initialize();
			(void)SendControl(ec);
		}
		else
		{
			LogDebug(Channel::Serial, "Raw TCP transport; no protocol handler to initialise");
		}
	}

	bool NetworkSerialPortImpl::is_open() const
	{
		return m_IsOpen && m_Socket.is_open();
	}

	void NetworkSerialPortImpl::close()
	{
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("NetworkSerialPortImpl::close", std::source_location::current());

		boost::system::error_code ec;

		close(ec);
		if (ec)
		{
			LogWarning(Channel::Serial, std::format("Error during network serial port close: {}", ec.message()));
			throw boost::system::system_error(ec);
		}
	}

	void NetworkSerialPortImpl::close(boost::system::error_code& ec)
	{
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("NetworkSerialPortImpl::close", std::source_location::current());

		if (is_open())
		{
			LogInfo(Channel::Serial, std::format("Closing network serial port: {}", m_EndpointName));
		}
		else
		{
			LogTrace(Channel::Serial, "Close called on already closed network serial port");
		}

		ec = {};

		AbandonPendingOpen();

		m_EndpointName.clear();
		m_IsOpen = false;

		if (m_ProtocolHandler)
		{
			auto shutdown_zone = Factory::ProfilingUnitFactory::Instance().CreateZone("NetworkSerialPortImpl::close -> shutdown_protocol", std::source_location::current());
			LogTrace(Channel::Serial, "Shutting down protocol handler");
			m_ProtocolHandler->Shutdown();
		}

		boost::system::error_code ignored;
		if (m_Socket.is_open())
		{
			auto socket_zone = Factory::ProfilingUnitFactory::Instance().CreateZone("NetworkSerialPortImpl::close -> shutdown_socket", std::source_location::current());
			LogTrace(Channel::Serial, "Shutting down TCP socket");
			m_Socket.shutdown(boost::asio::ip::tcp::socket::shutdown_both, ignored);
			m_Socket.close(ignored);
		}

		LogDebug(Channel::Serial, "Network serial port closed successfully");
	}

	void NetworkSerialPortImpl::cancel()
	{
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("NetworkSerialPortImpl::cancel", std::source_location::current());

		boost::system::error_code ec;

		cancel(ec);
		if (ec)
		{
			LogWarning(Channel::Serial, std::format("Error during cancel operation: {}", ec.message()));
			throw boost::system::system_error(ec);
		}
	}

	void NetworkSerialPortImpl::cancel(boost::system::error_code& ec)
	{
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("NetworkSerialPortImpl::cancel", std::source_location::current());

		if (!is_open())
		{
			LogWarning(Channel::Serial, "Attempted to cancel operations on closed network serial port");
			ec = boost::asio::error::bad_descriptor;
		}
		else
		{
			ec = {};

			LogDebug(Channel::Serial, "Cancelling pending operations");
			m_Socket.cancel(ec);

			if (ec)
			{
				LogWarning(Channel::Serial, std::format("Error cancelling operations: {}", ec.message()));
			}
		}
	}

	void NetworkSerialPortImpl::set_baud_rate(uint32_t rate, boost::system::error_code& ec)
	{
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("NetworkSerialPortImpl::set_baud_rate", std::source_location::current());

		LogDebug(Channel::Serial, std::format("Setting baud rate: {}", rate));
		m_Options.baud_rate = rate;

		if (m_ProtocolHandler)
		{
			m_ProtocolHandler->set_baud_rate(rate);
		}
		else
		{
			LogDebug(Channel::Serial, "Attempted to set baud rate but protocol handler is null");
		}

		ec = {};
		if (is_open())
		{
			(void)SendControl(ec);
		}
	}

	void NetworkSerialPortImpl::set_character_size(uint8_t bits, boost::system::error_code& ec)
	{
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("NetworkSerialPortImpl::set_character_size", std::source_location::current());

		LogDebug(Channel::Serial, std::format("Setting character size: {}", bits));
		m_Options.character_size = bits;

		if (m_ProtocolHandler)
		{
			m_ProtocolHandler->set_character_size(bits);
		}
		else
		{
			LogDebug(Channel::Serial, "Attempted to set character size but protocol handler is null");
		}

		ec = {};
		if (is_open())
		{
			(void)SendControl(ec);
		}
	}

	void NetworkSerialPortImpl::set_flow_control(Serial::FlowControl fc, boost::system::error_code& ec)
	{
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("NetworkSerialPortImpl::set_flow_control", std::source_location::current());

		LogDebug(Channel::Serial, std::format("Setting flow control: {}", std::to_underlying(fc)));
		m_Options.flow_control = fc;

		if (m_ProtocolHandler)
		{
			m_ProtocolHandler->set_flow_control(fc);
		}
		else
		{
			LogDebug(Channel::Serial, "Attempted to set flow control but protocol handler is null");
		}

		ec = {};
		if (is_open())
		{
			(void)SendControl(ec);
		}
	}

	void NetworkSerialPortImpl::set_parity(Serial::Parity p, boost::system::error_code& ec)
	{
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("NetworkSerialPortImpl::set_parity", std::source_location::current());

		LogDebug(Channel::Serial, std::format("Setting parity: {}", std::to_underlying(p)));
		m_Options.parity = p;

		if (m_ProtocolHandler)
		{
			m_ProtocolHandler->set_parity(p);
		}
		else
		{
			LogDebug(Channel::Serial, "Attempted to set parity but protocol handler is null");
		}

		ec = {};
		if (is_open())
		{
			(void)SendControl(ec);
		}
	}

	void NetworkSerialPortImpl::set_stop_bits(Serial::StopBits sb, boost::system::error_code& ec)
	{
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("NetworkSerialPortImpl::set_stop_bits", std::source_location::current());

		LogDebug(Channel::Serial, std::format("Setting stop bits: {}", std::to_underlying(sb)));
		m_Options.stop_bits = sb;

		if (m_ProtocolHandler)
		{
			m_ProtocolHandler->set_stop_bits(sb);
		}
		else
		{
			LogDebug(Channel::Serial, "Attempted to set stop bits but protocol handler is null");
		}

		ec = {};
		if (is_open())
		{
			(void)SendControl(ec);
		}
	}

	std::size_t NetworkSerialPortImpl::read_some(const boost::asio::mutable_buffer& b)
	{
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("NetworkSerialPortImpl::read_some", std::source_location::current());

		boost::system::error_code ec;
		auto bytes = read_some(b, ec);
		if (ec)
		{
			LogWarning(Channel::Serial, std::format("Synchronous read_some failed: {}", ec.message()));
			throw boost::system::system_error(ec);
		}
		return bytes;
	}

	std::size_t NetworkSerialPortImpl::read_some(const boost::asio::mutable_buffer& b, boost::system::error_code& ec)
	{
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("NetworkSerialPortImpl::read_some", std::source_location::current());

		if (!is_open())
		{
			ec = boost::asio::error::bad_descriptor;
			return 0;
		}

		const auto bytes_read = m_Socket.read_some(boost::asio::buffer(b), ec);
		return CompleteRead(b, bytes_read, ec);
	}

	void NetworkSerialPortImpl::async_read_some(const boost::asio::mutable_buffer& b, ReadHandler handler)
	{
		m_Socket.async_read_some(boost::asio::buffer(b),
			[this, lifetime = std::weak_ptr<int>(m_Lifetime), b, handler = std::move(handler)](boost::system::error_code ec, std::size_t bytes_read)
			{
				if (lifetime.expired())
				{
					return;
				}

				// A cancelled read says nothing about the connection.
				if (boost::asio::error::operation_aborted != ec)
				{
					bytes_read = CompleteRead(b, bytes_read, ec);
				}
				handler(ec, bytes_read);
			});
	}

	std::size_t NetworkSerialPortImpl::CompleteRead(const boost::asio::mutable_buffer& b, std::size_t bytes_read, boost::system::error_code& ec)
	{
		if (ec)
		{
			if (ec == boost::asio::error::would_block || ec == boost::asio::error::try_again)
			{
				// Normal for non-blocking socket when no data is available.  Clear
				// ec so the throwing read_some(b) overload does not treat a benign
				// would_block as a fatal error, and so the two overloads agree.
				ec = {};
				return 0;
			}

			CloseAfterFailure("read", ec);
			return 0;
		}

		// Strip any RFC2217/telnet IAC control sequences before the bytes reach the
		// Jandy framing layer.  IAC (0xFF) is a legal value on the serial wire, so a
		// remote-injected IAC must never pass through raw.  The filter compacts the
		// surviving data bytes to the front of the same buffer.
		if (bytes_read > 0)
		{
			if (nullptr != m_ProtocolHandler)
			{
				auto* const raw = static_cast<uint8_t*>(b.data());
				bytes_read = m_ProtocolHandler->FilterInboundData(std::span<uint8_t>{ raw, bytes_read });

				// Answer the adapter. A failure here closes the port, and the next read reports it.
				boost::system::error_code ignored;
				(void)SendControl(ignored);
			}
		}

		LogTrace(Channel::Serial, std::format("Read {} bytes from network socket", bytes_read));
		return bytes_read;
	}

	void NetworkSerialPortImpl::CloseAfterFailure(const char* action, const boost::system::error_code& ec)
	{
		// The peer is gone.  Mark the port closed once on the transition, so that the engine
		// observes is_open()==false and can attempt a reconnect, and so that the log does not
		// fill up with the same warning.
		if (m_IsOpen)
		{
			LogWarning(Channel::Serial, std::format("Network serial port '{}' disconnected during {}: {}", m_EndpointName, action, ec.message()));
			m_IsOpen = false;
			boost::system::error_code ignored;
			m_Socket.shutdown(boost::asio::ip::tcp::socket::shutdown_both, ignored);
			m_Socket.close(ignored);
		}
	}

	bool NetworkSerialPortImpl::SendControl(boost::system::error_code& ec)
	{
		// Between the two bytes of a pair, the adapter would read these bytes as a different command.
		if ((nullptr == m_ProtocolHandler) || m_IsHalfPairSent || m_ProtocolHandler->IsSuspended())
		{
			return true;
		}

		while (!m_ProtocolHandler->PendingControl().empty())
		{
			const auto pending = m_ProtocolHandler->PendingControl();
			const auto sent = m_Socket.write_some(boost::asio::buffer(pending.data(), pending.size()), ec);
			if (ec)
			{
				if ((boost::asio::error::would_block == ec) || (boost::asio::error::try_again == ec))
				{
					// The rest goes with the next read or write.
					ec = {};
				}
				else
				{
					CloseAfterFailure("write", ec);
				}
				return false;
			}
			m_ProtocolHandler->ControlSent(sent);
		}
		return true;
	}

	std::size_t NetworkSerialPortImpl::WriteEscaped(std::span<const uint8_t> data, boost::system::error_code& ec)
	{
		using Serial::RFC2217::Constants::IAC;

		// The rest of a message can be discarded after the first byte of a pair. Complete the pair,
		// or the adapter reads the next message as a command.
		if (m_IsHalfPairSent && !data.empty() && (IAC != data.front()))
		{
			if ((0 == m_Socket.write_some(boost::asio::buffer(&IAC, 1), ec)) || ec)
			{
				return 0;
			}
			m_IsHalfPairSent = false;
		}

		std::vector<uint8_t> escaped;
		escaped.reserve(data.size() * 2);
		for (const uint8_t byte : data)
		{
			escaped.insert(escaped.end(), (IAC == byte) ? 2 : 1, byte);
		}

		// The last write stopped between the two bytes of a pair, so its first byte is already sent.
		const bool is_half_sent = m_IsHalfPairSent && !data.empty() && (IAC == data.front());
		auto unsent = std::span<const uint8_t>{ escaped }.subspan(is_half_sent ? 1 : 0);

		const auto sent = m_Socket.write_some(boost::asio::buffer(unsent.data(), unsent.size()), ec);
		if (ec || (0 == sent))
		{
			return 0;
		}

		std::size_t position = sent + (is_half_sent ? 1 : 0);
		std::size_t complete = 0;
		for (const uint8_t byte : data)
		{
			const std::size_t length = (IAC == byte) ? 2 : 1;
			if (position < length)
			{
				break;
			}
			position -= length;
			++complete;
		}
		m_IsHalfPairSent = (0 != position);
		return complete;
	}

	std::size_t NetworkSerialPortImpl::write_some(const boost::asio::const_buffer& b)
	{
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("NetworkSerialPortImpl::write_some", std::source_location::current());

		boost::system::error_code ec;
		auto bytes = write_some(b, ec);
		if (ec)
		{
			LogWarning(Channel::Serial, std::format("Synchronous write_some failed: {}", ec.message()));
			throw boost::system::system_error(ec);
		}
		return bytes;
	}

	std::size_t NetworkSerialPortImpl::write_some(const boost::asio::const_buffer& b, boost::system::error_code& ec)
	{
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("NetworkSerialPortImpl::write_some", std::source_location::current());

		if (!is_open())
		{
			ec = boost::asio::error::bad_descriptor;
			return 0;
		}

		if ((nullptr != m_ProtocolHandler) && m_ProtocolHandler->IsSuspended())
		{
			// An error, so that the caller discards the message: the panel would take a reply that
			// goes out later as the reply of another device.
			ec = boost::asio::error::no_buffer_space;
			return 0;
		}

		if (!m_IsHalfPairSent && !SendControl(ec))
		{
			return 0;
		}

		const auto bytes_written = (nullptr != m_ProtocolHandler)
			? WriteEscaped(std::span<const uint8_t>{ static_cast<const uint8_t*>(b.data()), b.size() }, ec)
			: m_Socket.write_some(boost::asio::buffer(b), ec);
		if (ec)
		{
			if (ec == boost::asio::error::would_block || ec == boost::asio::error::try_again)
			{
				// Normal for non-blocking socket when send buffer is full.  Clear ec
				// so the throwing write_some(b) overload does not treat a benign
				// would_block as a fatal error, and so the two overloads agree.
				ec = {};
				return 0;
			}

			CloseAfterFailure("write", ec);
			return 0;
		}

		LogTrace(Channel::Serial, std::format("Wrote {} bytes to network socket", bytes_written));
		return bytes_written;
	}

}
// namespace AqualinkAutomate::Serial::PortTypes
