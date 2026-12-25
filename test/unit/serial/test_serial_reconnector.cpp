#include <chrono>
#include <cstdint>
#include <format>
#include <functional>
#include <memory>
#include <optional>
#include <string>

#include <boost/asio/error.hpp>
#include <boost/asio/io_context.hpp>
#include <boost/asio/ip/tcp.hpp>
#include <boost/asio/write.hpp>
#include <boost/system/error_code.hpp>
#include <boost/test/unit_test.hpp>

#include "serial/port_types/network_serial_port_impl.h"
#include "serial/serial_port.h"
#include "serial/serial_reconnector.h"

#include "support/unit_test_hublocatorinjector.h"

using namespace AqualinkAutomate;
using namespace std::chrono_literals;

namespace asio = boost::asio;
using tcp = boost::asio::ip::tcp;

//=============================================================================
// Reconnecting a serial port that closed after a failure, over a loopback TCP
// connection: NetworkSerialPortImpl::async_open and SerialReconnector.
//
// Regression: a dropped remote serial connection was never reopened, so the
// application stayed deaf to the bus until it was restarted.
//=============================================================================

namespace
{
	constexpr Serial::SerialReconnector::Timing FAST_TIMING{ .check_interval = 1ms, .initial_backoff = 1ms, .maximum_backoff = 4ms };

	struct ReconnectFixture
	{
		asio::io_context io;
		Test::HubLocatorInjector hub_locator;
		std::optional<tcp::acceptor> acceptor;
		std::uint16_t port_number{ 0 };
		std::shared_ptr<Serial::SerialPort> serial_port;

		ReconnectFixture()
		{
			Listen();
			serial_port = std::make_shared<Serial::SerialPort>(
				std::make_unique<Serial::PortTypes::NetworkSerialPortImpl>(io.get_executor(), /*use_rfc2217=*/false), hub_locator);
		}

		void Listen()
		{
			acceptor.emplace(io);
			acceptor->open(tcp::v4());
			acceptor->set_option(tcp::acceptor::reuse_address(true));
			acceptor->bind(tcp::endpoint(asio::ip::make_address("127.0.0.1"), port_number));
			acceptor->listen();
			port_number = acceptor->local_endpoint().port();
		}

		std::string Endpoint() const { return std::format("127.0.0.1:{}", port_number); }

		tcp::socket Accept()
		{
			tcp::socket server(io);
			acceptor->accept(server);
			return server;
		}

		// Read until the port notices that its peer has gone.
		void ReadUntilClosed()
		{
			std::uint8_t byte{ 0 };
			for (int attempt = 0; (attempt < 100000) && serial_port->is_open(); ++attempt)
			{
				boost::system::error_code ec;
				(void)serial_port->read_some(asio::buffer(&byte, 1), ec);
			}
			BOOST_REQUIRE(!serial_port->is_open());
		}

		template<typename PREDICATE>
		bool RunUntil(PREDICATE predicate, std::chrono::milliseconds limit = 5000ms)
		{
			const auto deadline = std::chrono::steady_clock::now() + limit;
			// A predicate may read or write, so its successful call must be the last one.
			while (!predicate())
			{
				if (std::chrono::steady_clock::now() >= deadline)
				{
					return false;
				}
				io.run_one_for(5ms);
				io.restart();
			}
			return true;
		}
	};
}
// anonymous namespace

BOOST_FIXTURE_TEST_SUITE(TestSuite_SerialReconnector, ReconnectFixture)

// Regression: a serial bridge that accepts the connection but has lost its own link to the
// adapter left the application connected and without data.
BOOST_AUTO_TEST_CASE(SilentConnection_IsReopenedUntilDataArrives)
{
	auto timing = FAST_TIMING;
	// Much longer than a busy CI machine can stop this process between two reads, because such a
	// pause is also a silent connection.
	timing.silence_timeout = 500ms;
	auto reconnector = std::make_shared<Serial::SerialReconnector>(io.get_executor(), serial_port, Endpoint(), timing);

	serial_port->open(Endpoint());
	auto first = Accept();
	reconnector->Start();

	std::optional<tcp::socket> latest;
	int accepted = 0;
	std::function<void()> accept_next = [&]
		{
			acceptor->async_accept([&](const boost::system::error_code& ec, tcp::socket socket)
				{
					if (!ec)
					{
						++accepted;
						latest.emplace(std::move(socket));
						accept_next();
					}
				});
		};
	accept_next();
	BOOST_REQUIRE(RunUntil([&] { return accepted >= 2; }));

	// With data arriving, the connection is kept.
	std::uint8_t byte{ 0x10 };
	BOOST_REQUIRE(RunUntil([&] { return serial_port->is_open(); }));
	BOOST_REQUIRE(RunUntil([&]
		{
			boost::system::error_code ec;
			latest->write_some(asio::buffer(&byte, 1), ec);
			return serial_port->read_some(asio::buffer(&byte, 1), ec) > 0;
		}));
	const auto accepted_before = accepted;
	(void)RunUntil([&]
		{
			boost::system::error_code ec;
			latest->write_some(asio::buffer(&byte, 1), ec);
			(void)serial_port->read_some(asio::buffer(&byte, 1), ec);
			return false;
		}, 1250ms);
	BOOST_CHECK_EQUAL(accepted, accepted_before);
	BOOST_CHECK(serial_port->is_open());

	reconnector->Stop();
	acceptor->close();
	io.poll();
}

BOOST_AUTO_TEST_CASE(AsyncOpen_ConnectsWithoutBlocking)
{
	std::optional<boost::system::error_code> result;
	serial_port->async_open(Endpoint(), [&result](const boost::system::error_code& ec) { result = ec; });

	// Nothing completes until the executor runs.
	BOOST_CHECK(!result.has_value());
	BOOST_CHECK(!serial_port->is_open());

	BOOST_REQUIRE(RunUntil([&result] { return result.has_value(); }));
	BOOST_CHECK(!*result);
	BOOST_CHECK(serial_port->is_open());
}

BOOST_AUTO_TEST_CASE(AsyncOpen_ReportsFailureAndCanBeRetried)
{
	acceptor.reset();

	std::optional<boost::system::error_code> result;
	serial_port->async_open(Endpoint(), [&result](const boost::system::error_code& ec) { result = ec; });
	BOOST_REQUIRE(RunUntil([&result] { return result.has_value(); }));
	BOOST_CHECK(*result);
	BOOST_CHECK(!serial_port->is_open());

	Listen();
	result.reset();
	serial_port->async_open(Endpoint(), [&result](const boost::system::error_code& ec) { result = ec; });
	BOOST_REQUIRE(RunUntil([&result] { return result.has_value(); }));
	BOOST_CHECK(!*result);
	BOOST_CHECK(serial_port->is_open());
}

BOOST_AUTO_TEST_CASE(AsyncOpen_RejectsInvalidAndDuplicateRequests)
{
	std::optional<boost::system::error_code> invalid;
	serial_port->async_open("no-port-here", [&invalid](const boost::system::error_code& ec) { invalid = ec; });
	BOOST_REQUIRE(invalid.has_value());
	BOOST_CHECK(*invalid == asio::error::invalid_argument);

	serial_port->async_open(Endpoint(), [](const boost::system::error_code&) { /* completes later */ });

	std::optional<boost::system::error_code> duplicate;
	serial_port->async_open(Endpoint(), [&duplicate](const boost::system::error_code& ec) { duplicate = ec; });
	BOOST_REQUIRE(duplicate.has_value());
	BOOST_CHECK(*duplicate == asio::error::already_open);
}

BOOST_AUTO_TEST_CASE(AsyncOpen_IsAbandonedWhenThePortIsDestroyed)
{
	bool called = false;
	serial_port->async_open(Endpoint(), [&called](const boost::system::error_code&) { called = true; });
	serial_port.reset();

	io.run_for(50ms);
	BOOST_CHECK(!called);
}

BOOST_AUTO_TEST_CASE(DroppedConnection_IsReopened)
{
	serial_port->open(Endpoint());
	auto server = Accept();

	int reopened{ 0 };
	auto reconnector = std::make_shared<Serial::SerialReconnector>(io.get_executor(), serial_port, Endpoint(), FAST_TIMING);
	reconnector->OnReopened([&reopened] { ++reopened; });
	reconnector->Start();

	server.close();
	ReadUntilClosed();

	BOOST_REQUIRE(RunUntil([&reopened] { return reopened > 0; }));
	BOOST_CHECK(serial_port->is_open());
	BOOST_CHECK_EQUAL(reopened, 1);

	// The reopened port carries data again.
	auto second_server = Accept();
	const std::uint8_t sent{ 0x42 };
	asio::write(second_server, asio::buffer(&sent, 1));

	std::uint8_t received{ 0 };
	BOOST_CHECK(RunUntil([this, &received]
		{
			boost::system::error_code ec;
			return (1 == serial_port->read_some(asio::buffer(&received, 1), ec)) || (0 != received);
		}));
	BOOST_CHECK_EQUAL(received, sent);
}

BOOST_AUTO_TEST_CASE(UnavailablePeer_IsRetriedUntilItReturns)
{
	serial_port->open(Endpoint());
	auto server = Accept();

	auto reconnector = std::make_shared<Serial::SerialReconnector>(io.get_executor(), serial_port, Endpoint(), FAST_TIMING);
	reconnector->Start();

	acceptor.reset();
	server.close();
	ReadUntilClosed();

	BOOST_CHECK(!RunUntil([this] { return serial_port->is_open(); }, 50ms));

	Listen();
	BOOST_CHECK(RunUntil([this] { return serial_port->is_open(); }));
}

BOOST_AUTO_TEST_CASE(StoppedReconnector_LeavesThePortClosed)
{
	serial_port->open(Endpoint());
	auto server = Accept();

	auto reconnector = std::make_shared<Serial::SerialReconnector>(io.get_executor(), serial_port, Endpoint(), FAST_TIMING);
	reconnector->Start();
	reconnector->Stop();

	server.close();
	ReadUntilClosed();

	BOOST_CHECK(!RunUntil([this] { return serial_port->is_open(); }, 50ms));
}

BOOST_AUTO_TEST_SUITE_END()
