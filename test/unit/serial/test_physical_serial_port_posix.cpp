#include <array>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <optional>
#include <string>

#include <fcntl.h>
#include <unistd.h>

#include <boost/asio/buffer.hpp>
#include <boost/asio/error.hpp>
#include <boost/asio/io_context.hpp>
#include <boost/system/error_code.hpp>
#include <boost/test/unit_test.hpp>

#include "serial/port_types/physical_serial_port_impl.h"

using namespace AqualinkAutomate;

namespace asio = boost::asio;

//=============================================================================
// PhysicalSerialPortImpl against a pseudo-terminal.  POSIX only: CMake adds this
// file for Linux and macOS.
//
// Regression: an idle line was reported as end-of-file, so the application
// logged a disconnect on every poll and could not detect a real one.
//=============================================================================

namespace
{
	struct PseudoTerminal
	{
		int master{ ::posix_openpt(O_RDWR | O_NOCTTY) };
		std::string device;

		PseudoTerminal()
		{
			BOOST_REQUIRE(master >= 0);
			BOOST_REQUIRE_EQUAL(::grantpt(master), 0);
			BOOST_REQUIRE_EQUAL(::unlockpt(master), 0);
			device = ::ptsname(master);
		}

		~PseudoTerminal() { Unplug(); }

		void Unplug()
		{
			if (master >= 0)
			{
				::close(master);
				master = -1;
			}
		}
	};
}
// anonymous namespace

BOOST_FIXTURE_TEST_SUITE(TestSuite_PhysicalSerialPortPosix, PseudoTerminal)

BOOST_AUTO_TEST_CASE(IdleLine_IsNotAnError)
{
	asio::io_context io;
	Serial::PortTypes::PhysicalSerialPortImpl port(io.get_executor());
	port.open(device);

	std::array<std::uint8_t, 16> buffer{};
	boost::system::error_code ec;
	BOOST_CHECK_EQUAL(port.read_some(asio::buffer(buffer), ec), 0u);
	BOOST_CHECK_MESSAGE(!ec, ec.message());
	BOOST_CHECK(port.is_open());
	BOOST_CHECK_EQUAL(port.read_some(asio::buffer(buffer)), 0u);
}

BOOST_AUTO_TEST_CASE(ReceivedBytes_AreReturned)
{
	asio::io_context io;
	Serial::PortTypes::PhysicalSerialPortImpl port(io.get_executor());
	port.open(device);

	const std::array<std::uint8_t, 3> sent{ 0x10, 0x02, 0x33 };
	BOOST_REQUIRE_EQUAL(::write(master, sent.data(), sent.size()), 3);

	std::array<std::uint8_t, 16> buffer{};
	boost::system::error_code ec;
	BOOST_CHECK_EQUAL(port.read_some(asio::buffer(buffer), ec), 3u);
	BOOST_CHECK(!ec);
	BOOST_CHECK_EQUAL(buffer[2], 0x33);
}

BOOST_AUTO_TEST_CASE(UnpluggedDevice_ClosesThePort)
{
	asio::io_context io;
	Serial::PortTypes::PhysicalSerialPortImpl port(io.get_executor());
	port.open(device);

	Unplug();

	std::array<std::uint8_t, 16> buffer{};
	boost::system::error_code ec;
	BOOST_CHECK_EQUAL(port.read_some(asio::buffer(buffer), ec), 0u);
	BOOST_CHECK(ec);
	BOOST_CHECK(!port.is_open());

	BOOST_CHECK_EQUAL(port.write_some(asio::buffer(buffer), ec), 0u);
	BOOST_CHECK(ec == asio::error::bad_descriptor);
}

// Regression: with the earlier line settings, a read that waits for data on an idle line
// completed at once as end-of-file.
BOOST_AUTO_TEST_CASE(WaitingRead_CompletesOnlyWhenDataArrives)
{
	asio::io_context io;
	Serial::PortTypes::PhysicalSerialPortImpl port(io.get_executor());
	port.open(device);

	std::array<std::uint8_t, 16> buffer{};
	std::optional<std::size_t> received;
	port.async_read_some(asio::buffer(buffer), [&received](const boost::system::error_code& ec, std::size_t bytes_read)
		{
			BOOST_CHECK_MESSAGE(!ec, ec.message());
			received = bytes_read;
		});

	BOOST_CHECK_EQUAL(io.run_for(std::chrono::milliseconds(50)), 0u);
	BOOST_CHECK(!received.has_value());

	const std::uint8_t sent{ 0x42 };
	BOOST_REQUIRE_EQUAL(::write(master, &sent, 1), 1);
	(void)io.run_one_for(std::chrono::seconds(5));
	BOOST_REQUIRE(received.has_value());
	BOOST_CHECK_EQUAL(*received, 1u);
	BOOST_CHECK_EQUAL(buffer[0], sent);
	BOOST_CHECK(port.is_open());
}

BOOST_AUTO_TEST_CASE(WaitingRead_ClosesThePortWhenTheDeviceIsUnplugged)
{
	asio::io_context io;
	Serial::PortTypes::PhysicalSerialPortImpl port(io.get_executor());
	port.open(device);

	std::array<std::uint8_t, 16> buffer{};
	bool failed{ false };
	port.async_read_some(asio::buffer(buffer), [&failed](const boost::system::error_code& ec, std::size_t) { failed = ec.failed(); });

	Unplug();
	(void)io.run_one_for(std::chrono::seconds(5));
	BOOST_CHECK(failed);
	BOOST_CHECK(!port.is_open());
}

BOOST_AUTO_TEST_CASE(WaitingRead_IsDroppedWithThePort)
{
	asio::io_context io;
	std::array<std::uint8_t, 16> buffer{};
	bool called{ false };
	{
		Serial::PortTypes::PhysicalSerialPortImpl port(io.get_executor());
		port.open(device);
		port.async_read_some(asio::buffer(buffer), [&called](const boost::system::error_code&, std::size_t) { called = true; });
	}

	(void)io.run_for(std::chrono::milliseconds(20));
	BOOST_CHECK(!called);
}

BOOST_AUTO_TEST_SUITE_END()
