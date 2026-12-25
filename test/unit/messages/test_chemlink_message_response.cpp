#include <cstdint>
#include <span>
#include <string>
#include <vector>

#include <boost/test/unit_test.hpp>

#include "jandy/messages/chemlink/chemlink_message_response.h"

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

BOOST_AUTO_TEST_SUITE(ChemlinkMessage_Response_TestSuite)

BOOST_AUTO_TEST_CASE(ReadingsReply_HasOrpAndPh)
{
	ChemlinkMessage_Response msg;
	BOOST_REQUIRE(Decode(msg, MakePacket(0x00, 0x21, { 0x02, 0x4e, 0x00, 0x4a, 0x00, 0x00 })));

	BOOST_CHECK_EQUAL(msg.Command(), 0x02);
	BOOST_CHECK(msg.ORPMillivolts() == static_cast<uint16_t>(780));
	BOOST_REQUIRE(msg.pH().has_value());
	BOOST_CHECK_CLOSE(msg.pH().value(), 7.4F, 0.01F);
	BOOST_CHECK(msg.ToString().contains("780 mV"));
	BOOST_CHECK(msg.ToString().contains("7.4"));
}

BOOST_AUTO_TEST_CASE(OtherOrShortReply_HasNoReadings)
{
	ChemlinkMessage_Response msg;

	BOOST_REQUIRE(Decode(msg, MakePacket(0x00, 0x21, { 0x09, 0x4e, 0x00, 0x4a, 0x00, 0x00 })));
	BOOST_CHECK_EQUAL(msg.Command(), 0x09);
	BOOST_CHECK(!msg.ORPMillivolts().has_value());
	BOOST_CHECK(!msg.pH().has_value());

	// The pH would be the checksum.
	BOOST_REQUIRE(Decode(msg, MakePacket(0x00, 0x21, { 0x02, 0x4e, 0x00 })));
	BOOST_CHECK(!msg.ORPMillivolts().has_value());

	BOOST_CHECK(!Decode(msg, { 0x10, 0x02, 0x00, 0x21 }));
}

BOOST_AUTO_TEST_SUITE_END()
