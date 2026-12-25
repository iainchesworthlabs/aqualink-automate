#include <cstdint>
#include <span>
#include <string>
#include <vector>

#include <boost/test/unit_test.hpp>

#include "jandy/messages/epump/epump_message_rpm.h"
#include "jandy/messages/epump/epump_message_status.h"
#include "jandy/messages/epump/epump_message_stop.h"
#include "jandy/messages/epump/epump_message_watts.h"

using namespace AqualinkAutomate::Messages;

namespace
{
	std::vector<uint8_t> MakePacket(uint8_t dest, uint8_t msg_type, const std::vector<uint8_t>& payload)
	{
		std::vector<uint8_t> pkt{ 0x10, 0x02, dest, msg_type };
		pkt.insert(pkt.end(), payload.begin(), payload.end());
		pkt.insert(pkt.end(), { 0x00, 0x10, 0x03 });
		return pkt;
	}

	template<typename MESSAGE>
	bool Decode(MESSAGE& msg, const std::vector<uint8_t>& pkt)
	{
		return msg.DeserializeContents(std::span<const uint8_t>(pkt));
	}
}

BOOST_AUTO_TEST_SUITE(EPumpMessages_TestSuite)

BOOST_AUTO_TEST_CASE(SpeedRequest_HasQuarterRpmAfterTheFirstByte)
{
	EPumpMessage_RPM msg;
	BOOST_REQUIRE(Decode(msg, MakePacket(0x78, 0x44, { 0x00, 0xf8, 0x2a })));
	BOOST_CHECK_EQUAL(msg.RPM(), 2750);
	BOOST_CHECK(msg.ToString().contains("2750"));

	BOOST_CHECK(!Decode(msg, MakePacket(0x78, 0x44, { 0x00, 0xf8 })));
}

BOOST_AUTO_TEST_CASE(ValueRequest_HasTheSelector)
{
	EPumpMessage_Watts msg;
	BOOST_REQUIRE(Decode(msg, MakePacket(0x78, 0x45, { 0x00, 0x05 })));
	BOOST_CHECK_EQUAL(msg.Selector(), 5);

	BOOST_CHECK(!Decode(msg, MakePacket(0x78, 0x45, { 0x00 })));
}

BOOST_AUTO_TEST_CASE(Stop_NeedsNoPayload)
{
	EPumpMessage_Stop msg;
	BOOST_CHECK(Decode(msg, MakePacket(0x78, 0x42, {})));
}

BOOST_AUTO_TEST_CASE(Reply_ToSpeedRequest_HasRpm)
{
	EPumpMessage_Status msg;
	BOOST_REQUIRE(Decode(msg, MakePacket(0x00, 0x1f, { 0x44, 0x00, 0xf8, 0x2a, 0x00 })));
	BOOST_CHECK_EQUAL(msg.SubCommand(), 0x44);
	BOOST_CHECK(msg.RPM() == static_cast<uint16_t>(2750));
	BOOST_CHECK(!msg.Watts().has_value());
}

BOOST_AUTO_TEST_CASE(Reply_ToValueRequest_HasTheValueOfTheSelector)
{
	EPumpMessage_Status msg;
	BOOST_REQUIRE(Decode(msg, MakePacket(0x00, 0x1f, { 0x45, 0x00, 0x05, 0xdb, 0x03 })));
	BOOST_CHECK(msg.Watts() == static_cast<uint16_t>(987));
	BOOST_CHECK(!msg.RPM().has_value());

	BOOST_REQUIRE(Decode(msg, MakePacket(0x00, 0x1f, { 0x45, 0x00, 0x00, 0xf8, 0x2a })));
	BOOST_CHECK(msg.RPM() == static_cast<uint16_t>(2750));
	BOOST_CHECK(!msg.Watts().has_value());

	// We do not know what the other selectors mean.
	BOOST_REQUIRE(Decode(msg, MakePacket(0x00, 0x1f, { 0x45, 0x00, 0x03, 0xf8, 0x2a })));
	BOOST_CHECK(!msg.RPM().has_value());
	BOOST_CHECK(!msg.Watts().has_value());
}

BOOST_AUTO_TEST_CASE(Reply_OtherOrShort_HasNoValue)
{
	EPumpMessage_Status msg;
	BOOST_REQUIRE(Decode(msg, MakePacket(0x00, 0x1f, { 0x43, 0x0b, 0x00, 0x00, 0x00 })));
	BOOST_CHECK_EQUAL(msg.SubCommand(), 0x43);
	BOOST_CHECK(!msg.RPM().has_value());
	BOOST_CHECK(!msg.Watts().has_value());

	// The value would be the checksum and the end of the frame.
	BOOST_REQUIRE(Decode(msg, MakePacket(0x00, 0x1f, { 0x45, 0x00, 0x05 })));
	BOOST_CHECK(!msg.Watts().has_value());
	BOOST_REQUIRE(Decode(msg, MakePacket(0x00, 0x1f, { 0x44, 0x00 })));
	BOOST_CHECK(!msg.RPM().has_value());

	BOOST_CHECK(!Decode(msg, { 0x10, 0x02, 0x00, 0x1f }));
}

BOOST_AUTO_TEST_SUITE_END()
