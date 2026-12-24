#include <cstdint>
#include <vector>

#include <boost/asio/error.hpp>
#include <boost/test/unit_test.hpp>

#include "kernel/statistics_hub.h"

#include "support/unit_test_mockreplayharness.h"

using namespace AqualinkAutomate;

//=============================================================================
// ProtocolTask behaviour when the serial port misbehaves: failed writes, a
// full send buffer, and a port that closes.
//
// Regression: a message whose write failed stayed at the head of the queue for
// ever, so Poll() always reported work and the main loop never slept; and a
// zero-byte write (a full TCP send buffer) was retried without returning.
//=============================================================================

namespace
{
	const std::vector<std::uint8_t> FIRST{ 0x01, 0x02, 0x03, 0x04 };
	const std::vector<std::uint8_t> SECOND{ 0x05, 0x06 };

	struct FaultFixture
	{
		Test::MockReplayHarness harness;

		// Poll once with an idle line.
		bool PollIdle()
		{
			harness.SerialImpl().QueueReadData({}, boost::asio::error::would_block);
			return harness.ProtocolTask().Poll();
		}
	};
}
// anonymous namespace

BOOST_FIXTURE_TEST_SUITE(TestSuite_ProtocolTaskFaults, FaultFixture)

BOOST_AUTO_TEST_CASE(FailedWrite_DropsTheMessageAndContinues)
{
	auto& serial = harness.SerialImpl();
	serial.QueueWriteError(boost::asio::error::broken_pipe);
	serial.QueueWriteResponse(SECOND.size());

	harness.ProtocolTask().EnqueueWrite(FIRST);
	harness.ProtocolTask().EnqueueWrite(SECOND);

	BOOST_CHECK(PollIdle());
	BOOST_CHECK_EQUAL(harness.StatisticsHub()->Serial.TransmissionFailures, 1u);
	BOOST_CHECK_EQUAL(harness.StatisticsHub()->Serial.SerialWriteQueueDepth, 0u);
	BOOST_CHECK_EQUAL(serial.GetTotalBytesWritten(), SECOND.size());

	// Nothing is left to do, so the main loop may sleep.
	BOOST_CHECK(!PollIdle());
}

BOOST_AUTO_TEST_CASE(FullSendBuffer_IsRetriedOnTheNextPoll)
{
	auto& serial = harness.SerialImpl();
	serial.QueueWriteResponse(1);
	serial.QueueWriteResponse(0);

	harness.ProtocolTask().EnqueueWrite(FIRST);
	BOOST_CHECK(PollIdle());
	BOOST_CHECK_EQUAL(serial.GetWriteCallCount(), 2u);
	BOOST_CHECK_EQUAL(harness.StatisticsHub()->Serial.SerialWriteQueueDepth, 1u);

	// Still blocked: the message is kept, but that is not work.
	serial.QueueWriteResponse(0);
	BOOST_CHECK(!PollIdle());
	BOOST_CHECK_EQUAL(harness.StatisticsHub()->Serial.SerialWriteQueueDepth, 1u);

	serial.QueueWriteResponse(3);
	BOOST_CHECK(PollIdle());
	BOOST_CHECK_EQUAL(harness.StatisticsHub()->Serial.SerialWriteQueueDepth, 0u);
	BOOST_CHECK_EQUAL(serial.GetTotalBytesWritten(), FIRST.size());
}

BOOST_AUTO_TEST_CASE(ClosedPort_DiscardsUnsentReplies)
{
	auto& serial = harness.SerialImpl();
	serial.QueueWriteResponse(0);
	harness.ProtocolTask().EnqueueWrite(FIRST);
	BOOST_CHECK(!PollIdle());

	serial.close();
	const auto reads_before = serial.GetReadCallCount();
	BOOST_CHECK(!harness.ProtocolTask().Poll());
	BOOST_CHECK_EQUAL(serial.GetReadCallCount(), reads_before);

	// A reply from before the disconnect must not reach the bus afterwards.
	serial.open("test_device");
	serial.ClearWrittenData();
	BOOST_CHECK(!PollIdle());
	BOOST_CHECK(serial.GetWrittenData().empty());
}

BOOST_AUTO_TEST_SUITE_END()
