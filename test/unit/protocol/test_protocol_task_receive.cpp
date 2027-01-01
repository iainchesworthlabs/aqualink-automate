#include <chrono>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <sstream>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

#include <boost/log/core.hpp>
#include <boost/signals2/connection.hpp>
#include <boost/smart_ptr/make_shared_object.hpp>
#include <boost/test/unit_test.hpp>

#include "kernel/statistics_hub.h"
#include "logging/logging.h"
#include "logging/logging_severity_filter.h"
#include "logging/sinks/sink_console.h"
#include "platform/thread_cpu_time.h"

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

// A link that holds data back shows as a silence between two reads.
BOOST_AUTO_TEST_CASE(Message_KnowsTheSilencesBeforeItAndInIt)
{
	using namespace std::chrono_literals;

	std::vector<std::optional<Interfaces::MessageArrival>> arrivals;
	const boost::signals2::scoped_connection connection = Messages::AquariteMessage_Percent::GetSignal()->connect(
		[&](const Messages::AquariteMessage_Percent& message) { arrivals.push_back(message.Arrival()); });

	// Two messages in one read, with the start of a third one.
	const auto frame = PercentFrame();
	auto first_read = frame;
	first_read.push_back(0x00);
	first_read.insert(first_read.end(), frame.begin(), frame.end());
	first_read.insert(first_read.end(), frame.begin(), frame.begin() + 1);
	BOOST_CHECK(ProtocolTask().Receive(first_read));

	std::this_thread::sleep_for(20ms);
	BOOST_CHECK(ProtocolTask().Receive(std::span{ frame }.subspan(1)));
	std::this_thread::sleep_for(20ms);
	BOOST_CHECK(ProtocolTask().Receive(frame));

	BOOST_REQUIRE_EQUAL(arrivals.size(), 4u);
	for (const auto& arrival : arrivals)
	{
		BOOST_REQUIRE(arrival.has_value());
	}
	BOOST_CHECK(0ms == arrivals[0]->silence_before);
	BOOST_CHECK(0ms == arrivals[1]->silence_before);
	BOOST_CHECK(0ms == arrivals[1]->longest_gap);
	BOOST_CHECK(0ms == arrivals[2]->silence_before);
	BOOST_CHECK(20ms <= arrivals[2]->longest_gap);
	BOOST_CHECK(20ms <= arrivals[3]->silence_before);
	BOOST_CHECK(0ms == arrivals[3]->longest_gap);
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

// Regression: if the computer stopped the app while it handled a message, the reply went out at a
// time when the controller already polled the next address.
BOOST_AUTO_TEST_CASE(ReplyAfterAPauseOfTheApp_IsDropped)
{
	const boost::signals2::scoped_connection connection = Messages::AquariteMessage_Percent::GetSignal()->connect(
		[&](const Messages::AquariteMessage_Percent&)
		{
			ProtocolTask().EnqueueWrite({ 0x01, 0x02, 0x03 });
			std::this_thread::sleep_for(Protocol::ProtocolTask::REPLY_TIME_LIMIT);
		});

	BOOST_CHECK(ProtocolTask().Receive(PercentFrame()));
	BOOST_CHECK_EQUAL(SerialImpl().GetWriteCallCount(), 0u);
}

// The controller takes a missing number as 0, and it waits much longer for it.
BOOST_AUTO_TEST_CASE(AnswerThatTheControllerWaitsFor_IsSentAfterAPauseOfTheApp)
{
	const std::vector<std::uint8_t> answer{ 0x01, 0x02, 0x03 };
	SerialImpl().QueueWriteResponse(answer.size());

	const boost::signals2::scoped_connection connection = Messages::AquariteMessage_Percent::GetSignal()->connect(
		[&](const Messages::AquariteMessage_Percent&)
		{
			ProtocolTask().EnqueueWrite(answer, Protocol::ProtocolTask::ReplyTime::Long);
			std::this_thread::sleep_for(Protocol::ProtocolTask::REPLY_TIME_LIMIT);
		});

	BOOST_CHECK(ProtocolTask().Receive(PercentFrame()));
	BOOST_CHECK_EQUAL(SerialImpl().GetTotalBytesWritten(), answer.size());
}

BOOST_AUTO_TEST_CASE(MessageQueuedOutsideAHandler_IsSentStraightAway)
{
	const std::vector<std::uint8_t> message{ 0x01, 0x02, 0x03 };
	SerialImpl().QueueWriteResponse(message.size());

	ProtocolTask().EnqueueWrite(message);

	BOOST_CHECK_EQUAL(SerialImpl().GetTotalBytesWritten(), message.size());
}

// A wait, or a machine that does not run the application, must not look like slow code.
BOOST_AUTO_TEST_CASE(SlowMessage_LogsItsTypeAndItsProcessorTime)
{
	const auto text = boost::make_shared<std::ostringstream>();
	Logging::Sinks::ConsoleSinkConfig config;
	config.Stream = text;
	const auto sink = Logging::Sinks::MakeConsoleSink(config);
	const auto previous_level = Logging::SeverityFiltering::GetChannelFilterLevel(Logging::Channel::Protocol);
	Logging::SeverityFiltering::SetChannelFilterLevel(Logging::Channel::Protocol, Logging::Severity::Warning);
	boost::log::core::get()->add_sink(sink);

	const boost::signals2::scoped_connection connection = Messages::AquariteMessage_Percent::GetSignal()->connect(
		[](const Messages::AquariteMessage_Percent&) { std::this_thread::sleep_for(std::chrono::milliseconds{ 30 }); });
	BOOST_CHECK(ProtocolTask().Receive(PercentFrame()));

	sink->flush();
	boost::log::core::get()->remove_sink(sink);
	Logging::SeverityFiltering::SetChannelFilterLevel(Logging::Channel::Protocol, previous_level);

	const auto log = text->str();
	BOOST_TEST_CONTEXT(log)
	{
		BOOST_CHECK(log.contains("Slow message processing: took "));
		BOOST_CHECK(log.contains("(AquariteMessage_Percent)"));

		constexpr std::string_view LABEL{ " ms, with " };
		const auto label = log.find(LABEL);
		BOOST_REQUIRE_EQUAL(std::string::npos != label, Platform::ThreadCpuTime().has_value());
		if (std::string::npos != label)
		{
			BOOST_CHECK_LT(std::stod(log.substr(label + LABEL.size())), 20.0);
		}
	}
}

BOOST_AUTO_TEST_SUITE_END()
