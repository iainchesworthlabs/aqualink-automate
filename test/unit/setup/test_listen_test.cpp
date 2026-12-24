#include <algorithm>
#include <array>
#include <chrono>
#include <cstdint>
#include <deque>
#include <string>
#include <thread>
#include <vector>

#include <boost/asio/io_context.hpp>
#include <boost/asio/ip/tcp.hpp>
#include <boost/asio/write.hpp>
#include <boost/test/unit_test.hpp>

#include "interfaces/iserialportimpl.h"
#include "jandy/protocol/jandy_protocol_registration.h"
#include "protocol/message_generator_registry.h"
#include "setup/listen_test.h"

using namespace AqualinkAutomate;
using namespace std::chrono_literals;

namespace
{
	// A probe of the controller for the device at 0x40.
	const std::vector<std::uint8_t> PROBE{ 0x10, 0x02, 0x40, 0x00, 0x52, 0x10, 0x03 };

	// Gives out its data in small pieces, and counts what somebody tries to send.
	class FakePort : public Interfaces::ISerialPortImpl
	{
	public:
		std::deque<std::uint8_t> Data;
		bool Open{ true };
		std::size_t Writes{ 0 };

		void open(const std::string&) override { Open = true; }
		void open(const std::string&, boost::system::error_code&) override { Open = true; }
		bool is_open() const override { return Open; }
		void cancel() override {}
		void cancel(boost::system::error_code&) override {}
		void close() override { Open = false; }
		void close(boost::system::error_code&) override { Open = false; }

		void set_baud_rate(uint32_t, boost::system::error_code&) override {}
		void set_character_size(uint8_t, boost::system::error_code&) override {}
		void set_flow_control(Serial::FlowControl, boost::system::error_code&) override {}
		void set_parity(Serial::Parity, boost::system::error_code&) override {}
		void set_stop_bits(Serial::StopBits, boost::system::error_code&) override {}
		void set_read_timeout(std::chrono::milliseconds, boost::system::error_code&) override {}

		std::size_t read_some(const boost::asio::mutable_buffer& b) override
		{
			boost::system::error_code ignored;
			return read_some(b, ignored);
		}

		std::size_t read_some(const boost::asio::mutable_buffer& b, boost::system::error_code&) override
		{
			const auto count = std::min({ b.size(), Data.size(), std::size_t{ 5 } });
			std::copy_n(Data.begin(), count, static_cast<std::uint8_t*>(b.data()));
			Data.erase(Data.begin(), Data.begin() + static_cast<std::ptrdiff_t>(count));
			return count;
		}

		std::size_t write_some(const boost::asio::const_buffer&) override { return ++Writes; }
		std::size_t write_some(const boost::asio::const_buffer&, boost::system::error_code&) override { return ++Writes; }
	};

	struct ListenFixture
	{
		ListenFixture()
		{
			Protocol::MessageGeneratorRegistry::Instance().Clear();
			Jandy::Protocol::RegisterMessageGenerator();
		}

		~ListenFixture()
		{
			Protocol::MessageGeneratorRegistry::Instance().Clear();
		}

		FakePort Port;
	};
}
// unnamed namespace

BOOST_FIXTURE_TEST_SUITE(TestSuite_SetupListenTest, ListenFixture)

BOOST_AUTO_TEST_CASE(ControllerMessages_AreCountedAndNothingIsSent)
{
	for (int i = 0; i < 100; ++i)
	{
		Port.Data.insert(Port.Data.end(), PROBE.begin(), PROBE.end());
	}

	const auto started = std::chrono::steady_clock::now();
	const auto result = Setup::Listen(Port, 30s);

	BOOST_TEST((Setup::ListenOutcome::Messages == result.Outcome));
	BOOST_TEST(result.MessagesReceived >= 20u);
	BOOST_TEST(Port.Writes == 0u);
	BOOST_TEST((std::chrono::steady_clock::now() - started < 10s), "the test ends when it is sure");
}

BOOST_AUTO_TEST_CASE(NoData_IsSilent)
{
	const auto result = Setup::Listen(Port, 60ms);

	BOOST_TEST((Setup::ListenOutcome::Silent == result.Outcome));
	BOOST_TEST(result.BytesReceived == 0u);
}

BOOST_AUTO_TEST_CASE(DataWithoutMessages_IsUnreadable)
{
	Port.Data.assign(200, 0x55);
	const auto result = Setup::Listen(Port, 60ms);

	BOOST_TEST((Setup::ListenOutcome::Unreadable == result.Outcome));
	BOOST_TEST(result.BytesReceived == 200u);
}

BOOST_AUTO_TEST_CASE(PortThatDoesNotExist_ReportsWhy)
{
	const auto result = Setup::RunListenTest({ .SerialPort = "/does/not/exist" }, 60ms);

	BOOST_TEST((Setup::ListenOutcome::OpenFailed == result.Outcome));
	BOOST_TEST(!result.Detail.empty());
}

BOOST_AUTO_TEST_CASE(NetworkPort_IsTestedOverRawTcp)
{
	boost::asio::io_context io_context;
	boost::asio::ip::tcp::acceptor acceptor{ io_context, { boost::asio::ip::make_address("127.0.0.1"), 0 } };
	const auto endpoint = "127.0.0.1:" + std::to_string(acceptor.local_endpoint().port());

	std::size_t bytes_from_client{ 0 };
	std::thread server([&]()
		{
			auto socket = acceptor.accept();
			for (int i = 0; i < 30; ++i)
			{
				boost::system::error_code ignored;
				boost::asio::write(socket, boost::asio::buffer(PROBE), ignored);
			}
			std::array<char, 64> received{};
			boost::system::error_code ec;
			bytes_from_client = socket.read_some(boost::asio::buffer(received), ec);
		});

	const auto result = Setup::RunListenTest({ .RemoteSerialPort = endpoint, .Rfc2217 = false }, 5s);
	server.join();

	BOOST_TEST_MESSAGE(result.Detail);
	BOOST_TEST((Setup::ListenOutcome::Messages == result.Outcome));
	BOOST_TEST(bytes_from_client == 0u);
}

BOOST_AUTO_TEST_SUITE_END()
