#include <cstdint>
#include <memory>
#include <span>
#include <vector>

#include <boost/test/unit_test.hpp>

#include "kernel/statistics_hub.h"

#include "jandy/messages/jandy_message_ids.h"

#include "support/unit_test_mockreplayharness.h"
#include "support/unit_test_protocolmessagebuilder.h"

using namespace AqualinkAutomate;

//=============================================================================
// ProtocolTask::Receive() handles bytes without reading the serial port.
//=============================================================================

namespace
{
	constexpr std::uint8_t SWG_DEVICE_ID = 0x50;

	std::vector<std::uint8_t> PercentFrame()
	{
		return Test::MessageBuilder::CreateValidChecksummedMessage(
			SWG_DEVICE_ID, static_cast<std::uint8_t>(Messages::JandyMessageIds::AQUARITE_Percent), { 40 });
	}
}
// anonymous namespace

BOOST_FIXTURE_TEST_SUITE(TestSuite_ProtocolTaskReceive, Test::MockReplayHarness)

BOOST_AUTO_TEST_CASE(CompleteMessage_IsDecodedWithoutReadingThePort)
{
	BOOST_CHECK(ProtocolTask().Receive(PercentFrame()));

	BOOST_CHECK_EQUAL(StatisticsHub()->LatencyMetrics.MessageProcessingLatency.TotalSampleCount(), 1u);
	BOOST_CHECK_EQUAL(SerialImpl().GetReadCallCount(), 0u);
}

BOOST_AUTO_TEST_CASE(MessageSplitAcrossCalls_IsDecodedOnce)
{
	const auto frame = PercentFrame();
	const std::span<const std::uint8_t> bytes{ frame };

	BOOST_CHECK(!ProtocolTask().Receive(bytes.first(4)));
	BOOST_CHECK(ProtocolTask().Receive(bytes.subspan(4)));

	BOOST_CHECK_EQUAL(StatisticsHub()->LatencyMetrics.MessageProcessingLatency.TotalSampleCount(), 1u);
}

BOOST_AUTO_TEST_CASE(QueuedReply_IsSentStraightAway)
{
	const std::vector<std::uint8_t> reply{ 0x01, 0x02, 0x03 };
	SerialImpl().QueueWriteResponse(reply.size());
	ProtocolTask().EnqueueWrite(reply);

	BOOST_CHECK(ProtocolTask().Receive(PercentFrame()));

	BOOST_CHECK_EQUAL(SerialImpl().GetTotalBytesWritten(), reply.size());
}

BOOST_AUTO_TEST_SUITE_END()
