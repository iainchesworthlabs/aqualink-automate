#include <array>
#include <chrono>
#include <cstdint>
#include <memory>
#include <optional>
#include <vector>

#include <boost/asio/buffer.hpp>
#include <boost/asio/error.hpp>
#include <boost/asio/io_context.hpp>
#include <boost/asio/ip/tcp.hpp>
#include <boost/asio/write.hpp>
#include <boost/signals2/connection.hpp>
#include <boost/system/error_code.hpp>
#include <boost/test/unit_test.hpp>

#include "kernel/statistics_hub.h"
#include "protocol/protocol_thread.h"
#include "serial/port_types/network_serial_port_impl.h"
#include "serial/serial_port.h"

#include "jandy/messages/aquarite/aquarite_message_percent.h"
#include "jandy/messages/jandy_message_ids.h"

#include "support/unit_test_mockreplayharness.h"
#include "support/unit_test_protocolmessagebuilder.h"

using namespace AqualinkAutomate;
using namespace std::chrono_literals;

namespace asio = boost::asio;
using tcp = boost::asio::ip::tcp;

//=============================================================================
// ProtocolTask::StartReading() and StartReplay(): data is handled from the
// io_context, without anything calling Poll().
//=============================================================================

namespace
{
	const std::vector<std::uint8_t> REPLY{ 0x01, 0x02, 0x03 };

	std::vector<std::uint8_t> PercentFrame()
	{
		return Test::MessageBuilder::CreateValidChecksummedMessage(
			0x50, static_cast<std::uint8_t>(Messages::JandyMessageIds::AQUARITE_Percent), { 40 });
	}

	// A base class, so that it outlives the timers of the harness.
	struct IoContext
	{
		asio::io_context io;
	};

	// The harness registers the message generators and owns the hubs; the port and the
	// protocol task under test are separate, and use a loopback connection.
	struct ReadingFixture : public IoContext, public Test::MockReplayHarness
	{
		tcp::acceptor acceptor{ io, tcp::endpoint(asio::ip::make_address("127.0.0.1"), 0) };
		tcp::socket bridge{ io };
		std::shared_ptr<Serial::SerialPort> serial_port;
		std::optional<Protocol::ProtocolTask> task;
		boost::signals2::scoped_connection connection;
		std::size_t messages{ 0 };

		void Connect(bool use_rfc2217 = false)
		{
			serial_port = std::make_shared<Serial::SerialPort>(
				std::make_unique<Serial::PortTypes::NetworkSerialPortImpl>(io.get_executor(), use_rfc2217), HubLocatorRef());
			Open();
			task.emplace(serial_port, StatisticsHub());
			connection = Messages::AquariteMessage_Percent::GetSignal()->connect([this](const Messages::AquariteMessage_Percent&)
				{
					++messages;
					task->EnqueueWrite(REPLY);
				});
		}

		void Open()
		{
			serial_port->open("127.0.0.1:" + std::to_string(acceptor.local_endpoint().port()));
			bridge = acceptor.accept();
			bridge.non_blocking(true);
		}

		std::size_t BytesFromTask()
		{
			std::array<std::uint8_t, 256> buffer{};
			boost::system::error_code ec;
			return bridge.read_some(asio::buffer(buffer), ec);
		}

		template<typename PREDICATE>
		bool RunUntil(PREDICATE predicate)
		{
			const auto deadline = std::chrono::steady_clock::now() + 5s;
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

BOOST_FIXTURE_TEST_SUITE(TestSuite_ProtocolTaskReading, ReadingFixture)

BOOST_AUTO_TEST_CASE(MessagesAreHandledAndAnsweredWhenTheyArrive)
{
	Connect();
	task->StartReading(io.get_executor());

	for (std::size_t expected = 1; expected <= 3; ++expected)
	{
		asio::write(bridge, asio::buffer(PercentFrame()));
		BOOST_REQUIRE(RunUntil([&] { return messages == expected; }));

		std::size_t received{ 0 };
		BOOST_CHECK(RunUntil([&] { return (received += BytesFromTask()) == REPLY.size(); }));
	}
}

// The task must sleep, not spin, while the bus is silent.
BOOST_AUTO_TEST_CASE(SilentBus_RunsNoHandlers)
{
	Connect();
	task->StartReading(io.get_executor());

	BOOST_CHECK_EQUAL(io.run_for(100ms), 0u);
}

// The set-up bytes of an RFC 2217 server are not bus data, and must not end the reading.
BOOST_AUTO_TEST_CASE(ControlSequencesAlone_DoNotStopTheReading)
{
	Connect(/*use_rfc2217=*/true);
	task->StartReading(io.get_executor());

	asio::write(bridge, asio::buffer(std::array<std::uint8_t, 3>{ 255, 253, 44 }));
	(void)io.run_for(20ms);
	io.restart();
	BOOST_CHECK(!StatisticsHub()->Serial.LastReceived.has_value());

	asio::write(bridge, asio::buffer(PercentFrame()));
	BOOST_CHECK(RunUntil([&] { return messages == 1; }));
	BOOST_CHECK(StatisticsHub()->Serial.LastReceived.has_value());
}

BOOST_AUTO_TEST_CASE(LostConnection_ClosesThePortAndReadingCanStartAgain)
{
	Connect();
	task->StartReading(io.get_executor());

	// Half a message, which must not be joined to data of the next connection.
	auto partial = PercentFrame();
	partial.resize(4);
	asio::write(bridge, asio::buffer(partial));
	(void)io.run_for(20ms);
	io.restart();

	bridge.close();
	BOOST_REQUIRE(RunUntil([&] { return !serial_port->is_open(); }));

	Open();
	task->StartReading(io.get_executor());
	asio::write(bridge, asio::buffer(PercentFrame()));
	BOOST_CHECK(RunUntil([&] { return messages == 1; }));
}

BOOST_AUTO_TEST_CASE(CancelledRead_IsRepeatedWhileThePortIsOpen)
{
	Connect();
	task->StartReading(io.get_executor());
	serial_port->cancel();

	asio::write(bridge, asio::buffer(PercentFrame()));
	BOOST_CHECK(RunUntil([&] { return messages == 1; }));
}

BOOST_AUTO_TEST_CASE(DestroyedTask_IgnoresDataThatArrivesLater)
{
	Connect();
	task->StartReading(io.get_executor());
	connection.disconnect();
	task.reset();

	asio::write(bridge, asio::buffer(PercentFrame()));
	(void)io.run_for(20ms);
	BOOST_CHECK_EQUAL(messages, 0u);
}

// Starting twice must not put two reads on the port.
BOOST_AUTO_TEST_CASE(StartingAgain_HasNoEffectWhileReading)
{
	Connect();
	task->StartReading(io.get_executor());
	task->StartReading(io.get_executor());

	asio::write(bridge, asio::buffer(PercentFrame()));
	BOOST_CHECK(RunUntil([&] { return messages == 1; }));
	// Asio counts the event that the socket can be written again as one handler.
	BOOST_CHECK_LE(io.run_for(50ms), 1u);
}

// Nothing polls the port any more, so the task itself must send the rest of a message that
// the port accepted only in part.
BOOST_AUTO_TEST_CASE(PartlyAcceptedMessage_IsCompletedLater)
{
	SerialImpl().QueueReadData({}, asio::error::would_block);
	ProtocolTask().StartReading(io.get_executor());
	SerialImpl().QueueWriteResponse(1);
	SerialImpl().QueueWriteResponse(0);
	SerialImpl().QueueWriteResponse(0);
	SerialImpl().QueueWriteResponse(REPLY.size() - 1);

	ProtocolTask().EnqueueWrite(REPLY);
	BOOST_CHECK_EQUAL(SerialImpl().GetTotalBytesWritten(), 1u);

	BOOST_CHECK(RunUntil([&] { return SerialImpl().GetTotalBytesWritten() == REPLY.size(); }));
}

BOOST_AUTO_TEST_CASE(PortThatCannotWait_IsNotReadAgain)
{
	SerialImpl().QueueReadData({}, asio::error::would_block);
	const auto reads_before = SerialImpl().GetReadCallCount();
	ProtocolTask().StartReading(io.get_executor());

	BOOST_CHECK_EQUAL(io.run_for(20ms), 0u);
	BOOST_CHECK_LE(SerialImpl().GetReadCallCount() - reads_before, 1u);
}

BOOST_AUTO_TEST_CASE(Replay_ReadsOneChunkForEachPeriod)
{
	Test::MockReplayHarness replay(/*single_read_per_poll=*/true);
	for (int i = 0; i < 3; ++i)
	{
		replay.SerialImpl().QueueReadData(PercentFrame());
	}
	const auto start = std::chrono::steady_clock::now();
	replay.ProtocolTask().StartReplay(io.get_executor(), 10ms);

	BOOST_CHECK(RunUntil([&] { return replay.StatisticsHub()->LatencyMetrics.MessageProcessingLatency.TotalSampleCount() == 3u; }));
	BOOST_CHECK(std::chrono::steady_clock::now() - start >= 30ms);
}

BOOST_AUTO_TEST_SUITE_END()
