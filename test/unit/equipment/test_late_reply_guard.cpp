#include <algorithm>
#include <chrono>
#include <cstdint>
#include <optional>

#include <boost/test/unit_test.hpp>

#include "equipment/late_reply_guard.h"
#include "jandy/devices/jandy_device_id.h"
#include "jandy/devices/jandy_device_types.h"
#include "messages/jandy_message_ids.h"

using namespace AqualinkAutomate;
using Equipment::LateReplyGuard;
using Devices::Capabilities::ReplyLimit;
using Messages::JandyMessageIds;

namespace
{
	constexpr std::uint8_t MASTER{ 0x00 };
	constexpr std::uint8_t KEYPAD{ 0x08 };
	constexpr std::uint8_t OUR_ONETOUCH{ 0x41 };
	constexpr std::uint8_t ADAPTER{ 0x48 };
	constexpr std::uint8_t HEATER{ 0x38 };

	struct GuardFixture
	{
		std::optional<LateReplyGuard::Pause> Receive(std::uint8_t address, JandyMessageIds id)
		{
			const bool is_ours = (OUR_ONETOUCH == address) || (ADAPTER == address);
			return guard.OnMessage(Devices::JandyDeviceType(Devices::JandyDeviceId(address)), id, is_ours, now);
		}

		// The controller polls the adapter, and the app replies.
		void Ask(std::uint8_t type, std::uint8_t command)
		{
			BOOST_CHECK(!Receive(ADAPTER, JandyMessageIds::Status).has_value());
			guard.OnReplySent(type, command);
		}

		void AskAndAnswer(std::uint8_t type, std::uint8_t command)
		{
			Ask(type, command);
			BOOST_CHECK(!Receive(ADAPTER, JandyMessageIds::RSSA_DevStatus).has_value());
		}

		// A status message with no reply: the next message shows that there was none.
		std::optional<LateReplyGuard::Pause> SilentKeypad()
		{
			BOOST_CHECK(!Receive(KEYPAD, JandyMessageIds::Status).has_value());
			return Receive(HEATER, JandyMessageIds::Probe);
		}

		LateReplyGuard guard;
		LateReplyGuard::Clock::time_point now{ LateReplyGuard::Clock::now() };
	};
}

BOOST_FIXTURE_TEST_SUITE(LateReplyGuard_TestSuite, GuardFixture)

BOOST_AUTO_TEST_CASE(OneMissedAnswer_StopsKeysAndQueries)
{
	AskAndAnswer(0x06, 0x05);

	Ask(0x06, 0x05);
	const auto pause = Receive(KEYPAD, JandyMessageIds::Probe);
	BOOST_REQUIRE(pause.has_value());
	BOOST_CHECK(LateReplyGuard::FIRST_PAUSE == pause->duration);
	BOOST_CHECK(pause->reason.contains("06 05"));
	BOOST_CHECK(ReplyLimit::EmptyOnly == pause->limit);
	BOOST_CHECK(ReplyLimit::EmptyOnly == guard.Limit(now));
	BOOST_CHECK(ReplyLimit::None == guard.Limit(now + LateReplyGuard::FIRST_PAUSE));
}

BOOST_AUTO_TEST_CASE(SecondMissedAnswer_SoonAfterTheFirst_StopsAllReplies)
{
	const auto miss = [this]
	{
		AskAndAnswer(0x06, 0x05);
		Ask(0x06, 0x05);
		const auto pause = Receive(HEATER, JandyMessageIds::Probe);
		BOOST_REQUIRE(pause.has_value());
		return pause->limit;
	};

	BOOST_CHECK(ReplyLimit::EmptyOnly == miss());
	now += LateReplyGuard::REPEAT_PERIOD;
	BOOST_CHECK(ReplyLimit::EmptyOnly == miss());
	now += LateReplyGuard::FIRST_PAUSE;
	BOOST_CHECK(ReplyLimit::Silent == miss());
	BOOST_CHECK(ReplyLimit::Silent == guard.Limit(now));
}

// The next message came before the controller could hear the reply. This is a sign for each
// emulated device, and also for an empty reply.
BOOST_AUTO_TEST_CASE(NextMessageTooSoon_CountsAsAMissedAnswer)
{
	const auto reply_then_next_after = [this](std::chrono::milliseconds gap)
	{
		BOOST_CHECK(!Receive(OUR_ONETOUCH, JandyMessageIds::Status).has_value());
		guard.OnReplySent(0x80, 0x00, now);
		now += gap;
		return Receive(HEATER, JandyMessageIds::Probe);
	};

	BOOST_CHECK(!reply_then_next_after(LateReplyGuard::SHORTEST_EXCHANGE).has_value());

	const auto just_too_soon = LateReplyGuard::SHORTEST_EXCHANGE - std::chrono::milliseconds{ 1 };
	const auto first = reply_then_next_after(just_too_soon);
	BOOST_REQUIRE(first.has_value());
	BOOST_CHECK(ReplyLimit::EmptyOnly == first->limit);
	BOOST_CHECK(first->reason.contains("0x38"));

	const auto second = reply_then_next_after(std::chrono::milliseconds{ 0 });
	BOOST_REQUIRE(second.has_value());
	BOOST_CHECK(ReplyLimit::Silent == second->limit);
}

// The reply of a different device, or an echo of ours, does not end the exchange. Only the next
// message of the controller does.
BOOST_AUTO_TEST_CASE(NextMessageTooSoon_IsMeasuredToTheNextMessageOfTheController)
{
	BOOST_CHECK(!Receive(OUR_ONETOUCH, JandyMessageIds::Status).has_value());
	guard.OnReplySent(0x80, 0x00, now);
	BOOST_CHECK(!Receive(MASTER, JandyMessageIds::Ack).has_value());
	now += LateReplyGuard::SHORTEST_EXCHANGE;
	BOOST_CHECK(!Receive(HEATER, JandyMessageIds::Probe).has_value());

	// With no new reply, messages can follow each other at any speed.
	BOOST_CHECK(!Receive(HEATER, JandyMessageIds::Probe).has_value());
	BOOST_CHECK(!Receive(KEYPAD, JandyMessageIds::Probe).has_value());
}

BOOST_AUTO_TEST_CASE(NextMessageTooSoon_IsIgnoredWithoutATime)
{
	BOOST_CHECK(!Receive(OUR_ONETOUCH, JandyMessageIds::Status).has_value());
	guard.OnReplySent(0x80, 0x00);
	BOOST_CHECK(!Receive(HEATER, JandyMessageIds::Probe).has_value());
}

BOOST_AUTO_TEST_CASE(SilentPanel_AlsoCountsWhileOnlyEmptyRepliesGoOut)
{
	AskAndAnswer(0x06, 0x05);
	Ask(0x06, 0x05);
	BOOST_REQUIRE(Receive(HEATER, JandyMessageIds::Probe).has_value());

	const auto pause = SilentKeypad();
	BOOST_REQUIRE(pause.has_value());
	BOOST_CHECK(ReplyLimit::Silent == pause->limit);
}

BOOST_AUTO_TEST_CASE(QueryThatWasNeverAnswered_IsNoSign)
{
	for (int i = 0; i < 3; ++i)
	{
		Ask(0xFF, 0x05);
		BOOST_CHECK(!Receive(KEYPAD, JandyMessageIds::Probe).has_value());
	}
}

BOOST_AUTO_TEST_CASE(EmptyReply_NeedsNoAnswer)
{
	AskAndAnswer(0x06, 0x05);
	Ask(0x00, 0x00);
	BOOST_CHECK(!Receive(KEYPAD, JandyMessageIds::Probe).has_value());
}

BOOST_AUTO_TEST_CASE(RepliesOfOtherDevices_AreNotAdapterMessages)
{
	AskAndAnswer(0x06, 0x05);

	// The same bytes, but in reply to a different device.
	BOOST_CHECK(!Receive(OUR_ONETOUCH, JandyMessageIds::Status).has_value());
	guard.OnReplySent(0x06, 0x05);
	BOOST_CHECK(!Receive(KEYPAD, JandyMessageIds::Probe).has_value());
}

BOOST_AUTO_TEST_CASE(SilentPanel_StartsAPause)
{
	BOOST_CHECK(!Receive(KEYPAD, JandyMessageIds::Status).has_value());
	const auto pause = Receive(HEATER, JandyMessageIds::Probe);
	BOOST_REQUIRE(pause.has_value());
	BOOST_CHECK(pause->reason.contains("0x08"));
	BOOST_CHECK(ReplyLimit::Silent == pause->limit);
}

BOOST_AUTO_TEST_CASE(NormalTraffic_IsNoSign)
{
	// Probes of empty addresses, messages to an absent heater, and our own silent OneTouch.
	for (int i = 0; i < 3; ++i)
	{
		BOOST_CHECK(!Receive(KEYPAD, JandyMessageIds::Probe).has_value());
		BOOST_CHECK(!Receive(HEATER, JandyMessageIds::Heater_Request).has_value());
		BOOST_CHECK(!Receive(OUR_ONETOUCH, JandyMessageIds::Status).has_value());
	}
}

BOOST_AUTO_TEST_CASE(RealPanelThatIsDisconnected_IsNoSign)
{
	for (int i = 0; i < 30; ++i)
	{
		BOOST_CHECK(!Receive(KEYPAD, JandyMessageIds::Status).has_value());
		BOOST_CHECK(!Receive(MASTER, JandyMessageIds::Ack).has_value());
	}

	// The controller tries approximately ten times, and then only sends probes.
	for (int i = 0; i < 10; ++i)
	{
		BOOST_CHECK(!Receive(KEYPAD, JandyMessageIds::Status).has_value());
	}
	BOOST_CHECK(!Receive(KEYPAD, JandyMessageIds::Probe).has_value());
}

BOOST_AUTO_TEST_CASE(Pauses_GetLonger_AndStartAgainAfterACleanPeriod)
{
	auto expected = LateReplyGuard::FIRST_PAUSE;
	for (int i = 0; i < 6; ++i)
	{
		const auto pause = SilentKeypad();
		BOOST_REQUIRE(pause.has_value());
		BOOST_CHECK_EQUAL(pause->duration.count(), expected.count());

		// A new sign during the pause does not make it longer.
		BOOST_CHECK(!SilentKeypad().has_value());

		now += pause->duration;
		expected = std::min(expected * 2, LateReplyGuard::LONGEST_PAUSE);
	}

	now += LateReplyGuard::CLEAN_PERIOD;
	const auto pause = SilentKeypad();
	BOOST_REQUIRE(pause.has_value());
	BOOST_CHECK(LateReplyGuard::FIRST_PAUSE == pause->duration);
}

BOOST_AUTO_TEST_SUITE_END()
