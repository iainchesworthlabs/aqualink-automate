#include <chrono>
#include <cstdint>

#include <boost/test/unit_test.hpp>

#include "equipment/late_arrival_detector.h"

using namespace std::chrono_literals;
using AqualinkAutomate::Equipment::LateArrivalDetector;

namespace
{
	constexpr std::uint8_t MASTER{ 0x00 };
	constexpr std::uint8_t OUR_ONETOUCH{ 0x41 };
	constexpr std::uint8_t REAL_PANEL{ 0x33 };
	constexpr std::uint8_t EMPTY_ADDRESS{ 0x60 };

	// The time that the controller waits at an address where nothing replies.
	constexpr auto NO_ANSWER{ 50ms };

	struct DetectorFixture
	{
		bool IsHeld(std::uint8_t destination, LateArrivalDetector::Clock::duration silence, LateArrivalDetector::Clock::duration gap = 0ms)
		{
			now += silence + gap;
			return detector.OnMessage(destination, { .last_byte = now, .silence_before = silence, .longest_gap = gap }).has_value();
		}

		// A normal part of the bus traffic, after which the usual silences are known.
		void NormalTraffic()
		{
			for (int cycle = 0; cycle < 10; ++cycle)
			{
				BOOST_CHECK(!IsHeld(REAL_PANEL, NO_ANSWER));
				BOOST_CHECK(!IsHeld(MASTER, 10ms));
				BOOST_CHECK(!IsHeld(EMPTY_ADDRESS, 0ms));
			}
		}

		LateArrivalDetector detector;
		LateArrivalDetector::Clock::time_point now{};
	};
}

BOOST_FIXTURE_TEST_SUITE(LateArrivalDetector_TestSuite, DetectorFixture)

BOOST_AUTO_TEST_CASE(NormalSilences_AreNotADelay)
{
	NormalTraffic();
	BOOST_CHECK(!IsHeld(OUR_ONETOUCH, NO_ANSWER + 20ms));
}

BOOST_AUTO_TEST_CASE(SilenceInTheMiddleOfAMessage_IsADelay)
{
	NormalTraffic();
	BOOST_CHECK(!IsHeld(OUR_ONETOUCH, NO_ANSWER, 20ms));
	BOOST_CHECK(IsHeld(OUR_ONETOUCH, NO_ANSWER, 42ms));
}

BOOST_AUTO_TEST_CASE(SilenceBeforeAReply_IsADelay_AlsoForThePollBehindIt)
{
	NormalTraffic();
	BOOST_CHECK(!IsHeld(REAL_PANEL, NO_ANSWER));
	BOOST_CHECK(IsHeld(MASTER, 50ms));
	BOOST_CHECK(IsHeld(OUR_ONETOUCH, 0ms));

	// Later messages came at the correct time.
	BOOST_CHECK(!IsHeld(REAL_PANEL, NO_ANSWER));
}

BOOST_AUTO_TEST_CASE(SilenceAfterAReply_IsADelay)
{
	NormalTraffic();
	BOOST_CHECK(!IsHeld(REAL_PANEL, NO_ANSWER));
	BOOST_CHECK(!IsHeld(MASTER, 10ms));
	BOOST_CHECK(IsHeld(OUR_ONETOUCH, 42ms));
}

BOOST_AUTO_TEST_CASE(SilenceMuchLongerThanUsualForTheAddress_IsADelay)
{
	NormalTraffic();
	BOOST_CHECK(IsHeld(OUR_ONETOUCH, NO_ANSWER + 40ms));
}

// The controller waits 450 ms at some addresses. That is their usual silence.
BOOST_AUTO_TEST_CASE(AddressWithALongUsualSilence_IsNotADelay)
{
	for (int cycle = 0; cycle < 10; ++cycle)
	{
		BOOST_CHECK(!IsHeld(EMPTY_ADDRESS, NO_ANSWER));
		BOOST_CHECK(!IsHeld(OUR_ONETOUCH, 450ms));
	}
}

// After our reply, the controller goes on sooner than after no reply. A poll that the app left
// unanswered must not make the message behind it look late.
BOOST_AUTO_TEST_CASE(PollThatWeDidNotAnswer_DoesNotCountAsADelay)
{
	for (int cycle = 0; cycle < 10; ++cycle)
	{
		BOOST_CHECK(!IsHeld(OUR_ONETOUCH, (0 == cycle) ? 0ms : NO_ANSWER));
		detector.OnReplySent();
		BOOST_CHECK(!IsHeld(EMPTY_ADDRESS, 20ms));
	}

	BOOST_CHECK(!IsHeld(OUR_ONETOUCH, NO_ANSWER));
	BOOST_CHECK(!IsHeld(EMPTY_ADDRESS, NO_ANSWER));
}

BOOST_AUTO_TEST_CASE(FirstMessage_IsNotADelay)
{
	BOOST_CHECK(!IsHeld(OUR_ONETOUCH, 5000ms));
}

BOOST_AUTO_TEST_SUITE_END()
