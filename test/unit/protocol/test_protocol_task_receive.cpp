#include <cstdint>
#include <memory>
#include <span>
#include <vector>

#include <boost/signals2/connection.hpp>
#include <boost/test/unit_test.hpp>

#include "kernel/statistics_hub.h"

#include "jandy/messages/aquarite/aquarite_message_percent.h"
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

// A reply waits for the handlers of every message already received, then goes out before
// Receive() returns.
BOOST_AUTO_TEST_CASE(ReplyQueuedByAHandler_IsSentAfterTheHandlersFinish)
{
	const std::vector<std::uint8_t> reply{ 0x01, 0x02, 0x03 };
	SerialImpl().QueueWriteResponse(reply.size());

	std::size_t writes_during_handler = 0;
	const boost::signals2::scoped_connection connection = Messages::AquariteMessage_Percent::GetSignal()->connect(
		[&](const Messages::AquariteMessage_Percent&)
		{
			ProtocolTask().EnqueueWrite(reply);
			writes_during_handler = SerialImpl().GetWriteCallCount();
		});

	BOOST_CHECK(ProtocolTask().Receive(PercentFrame()));
	BOOST_CHECK_EQUAL(writes_during_handler, 0u);
	BOOST_CHECK_EQUAL(SerialImpl().GetTotalBytesWritten(), reply.size());
}

// The controller waits only a short time for a reply. If the next message is already here, a
// reply to the first would be taken as the answer of the address polled next.
BOOST_AUTO_TEST_CASE(ReplyToAMessageThatAnotherFollowed_IsDropped)
{
	const std::vector<std::uint8_t> reply{ 0x01, 0x02, 0x03 };
	SerialImpl().QueueWriteResponse(reply.size());

	const boost::signals2::scoped_connection connection = Messages::AquariteMessage_Percent::GetSignal()->connect(
		[&](const Messages::AquariteMessage_Percent&) { ProtocolTask().EnqueueWrite(reply); });

	auto bytes = PercentFrame();
	const auto second = PercentFrame();
	bytes.insert(bytes.end(), second.begin(), second.end());

	BOOST_CHECK(ProtocolTask().Receive(bytes));
	BOOST_CHECK_EQUAL(StatisticsHub()->LatencyMetrics.MessageProcessingLatency.TotalSampleCount(), 2u);
	BOOST_CHECK_EQUAL(SerialImpl().GetTotalBytesWritten(), reply.size());
}

// The start of the next message is enough: the controller has already begun to send it.
BOOST_AUTO_TEST_CASE(ReplyToAMessageThatAPartialOneFollowed_IsDropped)
{
	const boost::signals2::scoped_connection connection = Messages::AquariteMessage_Percent::GetSignal()->connect(
		[&](const Messages::AquariteMessage_Percent&) { ProtocolTask().EnqueueWrite({ 0x01, 0x02, 0x03 }); });

	auto bytes = PercentFrame();
	const auto second = PercentFrame();
	bytes.insert(bytes.end(), second.begin(), second.begin() + 4);

	BOOST_CHECK(ProtocolTask().Receive(bytes));
	BOOST_CHECK_EQUAL(SerialImpl().GetWriteCallCount(), 0u);
}

// The bus carries zero bytes between messages; they do not mean that the controller moved on.
BOOST_AUTO_TEST_CASE(ReplyToAMessageThatPaddingFollowed_IsSent)
{
	const std::vector<std::uint8_t> reply{ 0x01, 0x02, 0x03 };
	SerialImpl().QueueWriteResponse(reply.size());

	const boost::signals2::scoped_connection connection = Messages::AquariteMessage_Percent::GetSignal()->connect(
		[&](const Messages::AquariteMessage_Percent&) { ProtocolTask().EnqueueWrite(reply); });

	auto bytes = PercentFrame();
	bytes.insert(bytes.end(), 2, 0x00);

	BOOST_CHECK(ProtocolTask().Receive(bytes));
	BOOST_CHECK_EQUAL(SerialImpl().GetTotalBytesWritten(), reply.size());
}

BOOST_AUTO_TEST_CASE(MessageQueuedOutsideAHandler_IsSentStraightAway)
{
	const std::vector<std::uint8_t> message{ 0x01, 0x02, 0x03 };
	SerialImpl().QueueWriteResponse(message.size());

	ProtocolTask().EnqueueWrite(message);

	BOOST_CHECK_EQUAL(SerialImpl().GetTotalBytesWritten(), message.size());
}

BOOST_AUTO_TEST_SUITE_END()
