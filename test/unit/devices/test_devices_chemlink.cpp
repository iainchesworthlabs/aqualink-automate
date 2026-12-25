#include <chrono>
#include <cstdint>
#include <memory>
#include <vector>

#include <boost/test/unit_test.hpp>

#include "jandy/devices/chemlink_device.h"
#include "devices/capabilities/restartable.h"
#include "jandy/devices/jandy_device_id.h"
#include "jandy/devices/jandy_device_types.h"
#include "jandy/messages/jandy_message_ids.h"
#include "kernel/data_hub.h"

#include "support/unit_test_mockreplayharness.h"
#include "support/unit_test_protocolmessagebuilder.h"

using namespace AqualinkAutomate;
using namespace AqualinkAutomate::Devices;

//=============================================================================
// Jandy ChemLink device tests.
//
// The panel asks for the readings (command 0x02), and the ChemLink replies to the panel (address
// 0x00). The frames are those that the panel emulator and the ChemLink emulator (Rev T.0.1)
// exchanged. The emulator showed ORP 780 and pH 7.4 for READINGS.
//=============================================================================

namespace
{
	using Frame = std::vector<uint8_t>;

	constexpr uint8_t CHEMLINK_ID{ 0x80 };
	constexpr uint8_t OTHER_CHEMLINK_ID{ 0x81 };

	const Frame REQUEST{ 0x10, 0x02, CHEMLINK_ID, 0x02, 0x94, 0x10, 0x03 };
	const Frame READINGS{ 0x10, 0x02, 0x00, 0x21, 0x02, 0x4e, 0x00, 0x4a, 0x00, 0x00, 0xcd, 0x10, 0x03 };

	// Lets a test expire the watchdog. Now() returns the epoch, and PollAll() reads the real clock,
	// so after RearmAtEpoch() the deadline is always in the past.
	struct TestChemlinkDevice : public ChemlinkDevice
	{
		using ChemlinkDevice::ChemlinkDevice;
		std::chrono::steady_clock::time_point Now() const override { return std::chrono::steady_clock::time_point{}; }
		void RearmAtEpoch() { Kick(); }
	};

	struct ChemlinkFixture
	{
		Test::MockReplayHarness harness;
		TestChemlinkDevice device{ std::make_shared<JandyDeviceType>(JandyDeviceId(CHEMLINK_ID)), harness.HubLocatorRef() };
	};
}

BOOST_FIXTURE_TEST_SUITE(ChemlinkDevice_TestSuite, ChemlinkFixture)

BOOST_AUTO_TEST_CASE(Reply_GivesOrpAndPh)
{
	harness.Replay({ REQUEST, READINGS });

	BOOST_TEST(harness.StatisticsHub()->MessageErrors.ChecksumFailures == 0u);
	BOOST_TEST(harness.StatisticsHub()->MessageErrors.DeserializationFailures == 0u);

	BOOST_CHECK(device.ORPMillivolts() == static_cast<uint16_t>(780));
	BOOST_REQUIRE(device.pH().has_value());
	BOOST_CHECK_CLOSE(device.pH().value(), 7.4F, 0.01F);

	BOOST_CHECK(harness.DataHub()->ORP() == 780.0);
	BOOST_CHECK_CLOSE(harness.DataHub()->pH()(), 7.4F, 0.01F);
}

BOOST_AUTO_TEST_CASE(ReplyWithoutOurRequest_IsIgnored)
{
	harness.Replay({ READINGS });
	harness.Replay({ REQUEST, Test::MessageBuilder::CreateValidChecksummedMessage(OTHER_CHEMLINK_ID, 0x02, {}), READINGS });

	BOOST_CHECK(!device.ORPMillivolts().has_value());
	BOOST_CHECK(harness.DataHub()->ORP() == 0.0);
}

BOOST_AUTO_TEST_CASE(NoReplies_ClearTheReadings)
{
	harness.Replay({ REQUEST, READINGS });

	device.RearmAtEpoch();
	Capabilities::Restartable::PollAll();

	BOOST_CHECK(Capabilities::CommsState::Lost == device.Comms());
	BOOST_CHECK(!device.pH().has_value());
	BOOST_CHECK(harness.DataHub()->ORP() == 0.0);
	BOOST_CHECK_EQUAL(harness.DataHub()->pH()(), 0.0F);
}

BOOST_AUTO_TEST_SUITE_END()
