#include <chrono>
#include <cstdint>
#include <memory>
#include <vector>

#include <boost/test/unit_test.hpp>

#include "devices/capabilities/comms_reporting.h"
#include "devices/capabilities/restartable.h"
#include "jandy/devices/aquarite_device.h"
#include "jandy/devices/jandy_device_id.h"
#include "jandy/devices/jandy_device_types.h"
#include "jandy/messages/jandy_message_ids.h"

#include "support/unit_test_mockreplayharness.h"
#include "support/unit_test_protocolmessagebuilder.h"

using namespace AqualinkAutomate;
using namespace AqualinkAutomate::Devices::Capabilities;

namespace
{
	class TestReporter : public CommsReporting
	{
	public:
		using CommsReporting::CommsReporting;
		using CommsReporting::ReportCommsActive;
		using CommsReporting::ReportCommsLost;
	};

	// Pins the watchdog clock to the epoch, so that PollAll(), which reads the real
	// clock, always finds the deadline in the past.
	class TestAquariteDevice : public Devices::AquariteDevice
	{
	public:
		using Devices::AquariteDevice::AquariteDevice;
		std::chrono::steady_clock::time_point Now() const override { return {}; }
	};

	constexpr std::uint8_t SWG_ID = 0x50;
	constexpr std::uint8_t MASTER_ID = 0x00;

	std::vector<std::uint8_t> MakeFrame(std::uint8_t destination, Messages::JandyMessageIds id, std::vector<std::uint8_t> payload)
	{
		return Test::MessageBuilder::CreateValidChecksummedMessage(destination, static_cast<std::uint8_t>(id), payload);
	}
}

BOOST_AUTO_TEST_SUITE(TestSuite_CommsReporting)

BOOST_AUTO_TEST_CASE(LostIsReportedOnlyAfterTheDeviceHasReplied)
{
	TestReporter device(CommsDeviceKind::Heater, 0x68);
	BOOST_CHECK(CommsState::NeverHeard == device.Comms());
	BOOST_CHECK_EQUAL(device.CommsBusId(), "0x68");

	device.ReportCommsLost();
	BOOST_CHECK(CommsState::NeverHeard == device.Comms());

	device.ReportCommsActive();
	BOOST_CHECK(CommsState::Active == device.Comms());

	device.ReportCommsLost();
	BOOST_CHECK(CommsState::Lost == device.Comms());

	device.ReportCommsActive();
	BOOST_CHECK(CommsState::Active == device.Comms());
}

// The controller keeps polling a cell that has stopped replying. Those polls must not
// make the cell look alive.
BOOST_AUTO_TEST_CASE(AquariteDevice_PollsFromTheControllerAreNotReplies)
{
	Test::MockReplayHarness harness;
	auto device_id = std::make_shared<Devices::JandyDeviceType>(Devices::JandyDeviceId(SWG_ID));
	auto& device = harness.AddDevice<TestAquariteDevice>(device_id);

	harness.Replay(MakeFrame(SWG_ID, Messages::JandyMessageIds::AQUARITE_Percent, { 0x3C }));
	BOOST_CHECK(CommsState::NeverHeard == device.Comms());

	harness.Replay(MakeFrame(MASTER_ID, Messages::JandyMessageIds::AQUARITE_PPM, { 0x20, 0x00 }));
	BOOST_CHECK(CommsState::Active == device.Comms());

	harness.Replay(MakeFrame(SWG_ID, Messages::JandyMessageIds::AQUARITE_Percent, { 0x3C }));
	Restartable::PollAll();
	BOOST_CHECK(CommsState::Lost == device.Comms());

	harness.Replay(MakeFrame(SWG_ID, Messages::JandyMessageIds::AQUARITE_Percent, { 0x3C }));
	BOOST_CHECK(CommsState::Lost == device.Comms());

	harness.Replay(MakeFrame(MASTER_ID, Messages::JandyMessageIds::AQUARITE_PPM, { 0x20, 0x00 }));
	BOOST_CHECK(CommsState::Active == device.Comms());
}

BOOST_AUTO_TEST_SUITE_END()
