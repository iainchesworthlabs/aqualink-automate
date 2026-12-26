#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

#include <boost/test/unit_test.hpp>

#include "jandy/factories/jandy_message_factory_registration.h"
#include "jandy/messages/iaq/iaq_message_control_ready.h"
#include "jandy/messages/light/light_message_status.h"

#include "support/unit_test_protocolmessagebuilder.h"

using namespace AqualinkAutomate;
using namespace AqualinkAutomate::Messages;

namespace
{
	constexpr uint8_t CMD_STATUS{ 0x31 };

	// Only the two decoded bytes have a value.
	std::vector<uint8_t> MakeFrame(uint8_t destination, uint8_t brightness, uint8_t state)
	{
		std::vector<uint8_t> payload(45, 0x00);
		payload[LightMessage_Status::Index_Brightness - 4] = brightness;
		payload[LightMessage_Status::Index_State - 4] = state;
		return Test::MessageBuilder::CreateValidChecksummedMessage(destination, CMD_STATUS, payload);
	}
}

BOOST_AUTO_TEST_SUITE(LightMessage_Status_TestSuite)

BOOST_AUTO_TEST_CASE(TestConstruction_Defaults)
{
	LightMessage_Status msg;
	BOOST_CHECK(msg.State() == LightStates::Unknown);
	BOOST_CHECK(!msg.IsOn());
	BOOST_CHECK_EQUAL(msg.Brightness(), 0);
}

BOOST_AUTO_TEST_CASE(TestDeserialize_OnAndOff)
{
	LightMessage_Status msg;

	const auto on = MakeFrame(0x00, 50, 0x81);
	BOOST_REQUIRE(msg.DeserializeContents(std::span<const uint8_t>(on)));
	BOOST_CHECK(msg.IsOn());
	BOOST_CHECK_EQUAL(msg.Brightness(), 50);

	const auto off = MakeFrame(0x00, 25, 0x01);
	BOOST_REQUIRE(msg.DeserializeContents(std::span<const uint8_t>(off)));
	BOOST_CHECK(msg.State() == LightStates::Off);
	BOOST_CHECK_EQUAL(msg.Brightness(), 25);
}

BOOST_AUTO_TEST_CASE(TestDeserialize_TooShort)
{
	// The state byte would be the checksum.
	std::vector<uint8_t> data(static_cast<std::size_t>(LightMessage_Status::Index_State) + 3, 0xFF);

	LightMessage_Status msg;
	BOOST_CHECK(!msg.DeserializeContents(std::span<const uint8_t>(data)));
	BOOST_CHECK(msg.State() == LightStates::Unknown);
}

// An iAqualink gets the same command from the controller, with a different meaning.
BOOST_AUTO_TEST_CASE(TestFactory_OnlyAReplyIsALightStatus)
{
	const auto reply = Factory::JandyMessageFactoryT::CreateFromSerialData(MakeFrame(0x00, 50, 0x81));
	BOOST_REQUIRE(reply.has_value());
	BOOST_CHECK(nullptr != dynamic_cast<const LightMessage_Status*>(reply.value().get()));

	const auto request = Factory::JandyMessageFactoryT::CreateFromSerialData(Test::MessageBuilder::CreateValidChecksummedMessage(0x33, CMD_STATUS, {}));
	BOOST_REQUIRE(request.has_value());
	BOOST_CHECK(nullptr != dynamic_cast<const IAQMessage_ControlReady*>(request.value().get()));
}

BOOST_AUTO_TEST_SUITE_END()
