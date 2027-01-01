#include <chrono>
#include <cstdint>
#include <memory>
#include <vector>

#include <boost/test/unit_test.hpp>

#include "jandy/devices/epump_device.h"
#include "devices/capabilities/restartable.h"
#include "jandy/devices/jandy_device_id.h"
#include "jandy/devices/jandy_device_types.h"
#include "jandy/messages/jandy_message_ids.h"
#include "kernel/auxillary_devices/auxillary_device.h"
#include "kernel/auxillary_traits/auxillary_traits_types.h"

#include "support/unit_test_mockreplayharness.h"
#include "support/unit_test_protocolmessagebuilder.h"

using namespace AqualinkAutomate;
using namespace AqualinkAutomate::Devices;

//=============================================================================
// Jandy ePump device tests.
//
// The panel sends requests to the pump, and the pump replies to the panel (address 0x00). The
// requests are frames that the panel emulator sent to the ePump emulator (Rev T.0.1). The
// emulator does not fill in the command of its replies, so the replies here have the layout from
// the logs of AqualinkD users, with values of our own.
//=============================================================================

namespace
{
	namespace Traits = Kernel::AuxillaryTraitsTypes;

	using Frame = std::vector<uint8_t>;

	constexpr uint8_t PUMP_ID{ 0x78 };
	constexpr uint8_t OTHER_PUMP_ID{ 0x79 };

	// 2500 RPM = 10000 / 4 = 0x2710, and 0x10 has a 0x00 after it in a frame.
	const Frame REQUEST_SPEED_2500{ 0x10, 0x02, PUMP_ID, 0x44, 0x00, 0x10, 0x00, 0x27, 0x05, 0x10, 0x03 };
	const Frame REQUEST_WATTS{ 0x10, 0x02, PUMP_ID, 0x45, 0x00, 0x05, 0xd4, 0x10, 0x03 };
	const Frame REQUEST_STOP{ 0x10, 0x02, PUMP_ID, 0x42, 0xcc, 0x10, 0x03 };

	Frame Build(uint8_t destination, uint8_t command, const std::vector<uint8_t>& payload)
	{
		return Test::MessageBuilder::CreateValidChecksummedMessage(destination, command, payload);
	}

	Frame SpeedReply(uint16_t rpm)
	{
		const auto raw = static_cast<uint16_t>(rpm * 4);
		return Build(0x00, 0x1f, { 0x44, 0x00, static_cast<uint8_t>(raw & 0xFF), static_cast<uint8_t>(raw >> 8), 0x00 });
	}

	Frame WattsReply(uint16_t watts)
	{
		return Build(0x00, 0x1f, { 0x45, 0x00, 0x05, static_cast<uint8_t>(watts & 0xFF), static_cast<uint8_t>(watts >> 8) });
	}

	// Lets a test expire the watchdog. Now() returns the epoch, and PollAll() reads the real clock,
	// so after RearmAtEpoch() the deadline is always in the past.
	struct TestEPumpDevice : public EPumpDevice
	{
		using EPumpDevice::EPumpDevice;
		std::chrono::steady_clock::time_point Now() const override { return std::chrono::steady_clock::time_point{}; }
		void RearmAtEpoch() { Kick(); }
	};

	struct EPumpFixture
	{
		Test::MockReplayHarness harness;
		TestEPumpDevice device{ std::make_shared<JandyDeviceType>(JandyDeviceId(PUMP_ID)), harness.HubLocatorRef() };

		std::shared_ptr<Kernel::AuxillaryDevice> Pump() const
		{
			const auto pumps = harness.DataHub()->Pumps();
			return pumps.empty() ? nullptr : pumps.front();
		}
	};
}

BOOST_FIXTURE_TEST_SUITE(EPumpDevice_TestSuite, EPumpFixture)

// The panel also sends requests to pumps that do not exist, so a request must not make one.
BOOST_AUTO_TEST_CASE(RequestsAlone_ReportNothing)
{
	harness.Replay({ REQUEST_SPEED_2500, REQUEST_WATTS, REQUEST_STOP });

	BOOST_TEST(harness.StatisticsHub()->MessageErrors.ChecksumFailures == 0u);
	BOOST_CHECK(!device.ReportedRPM().has_value());
	BOOST_CHECK(!device.ReportedWatts().has_value());
	BOOST_CHECK(nullptr == Pump());
}

BOOST_AUTO_TEST_CASE(Replies_GiveSpeedAndPower_AndMakeAPump)
{
	harness.Replay({ REQUEST_SPEED_2500, SpeedReply(2500), REQUEST_WATTS, WattsReply(1234) });

	BOOST_CHECK(device.ReportedRPM() == static_cast<uint16_t>(2500));
	BOOST_CHECK(device.ReportedWatts() == static_cast<uint16_t>(1234));
	BOOST_CHECK_EQUAL(device.DescribeReadings().dump(), R"({"rpm":2500,"watts":1234})");

	const auto pump = Pump();
	BOOST_REQUIRE(nullptr != pump);
	BOOST_CHECK(pump->AuxillaryTraits.TryGet(Traits::PumpStatusTrait{}) == Kernel::PumpStatuses::Running);
	BOOST_CHECK(pump->AuxillaryTraits.TryGet(Traits::PumpSpeedTrait{}) == Kernel::PumpSpeeds::VariableSpeed);

	const auto readings = pump->AuxillaryTraits.TryGet(Traits::PumpReadingsTrait{});
	BOOST_REQUIRE(readings.has_value());
	BOOST_CHECK(readings->RPM == static_cast<uint16_t>(2500));
	BOOST_CHECK(readings->PowerWatts == static_cast<uint16_t>(1234));
	BOOST_CHECK(!readings->Flow.has_value());

	// The "Filter Pump" of the panel is a separate entry, and this one must not hide it.
	BOOST_CHECK(harness.DataHub()->FilterPumps().empty());
}

// While the pump is off, the panel asks for the power and sends "stop" in place of the speed.
BOOST_AUTO_TEST_CASE(Stop_SetsTheSpeedToZero)
{
	harness.Replay({ REQUEST_SPEED_2500, SpeedReply(2500), REQUEST_WATTS, WattsReply(4), REQUEST_STOP });

	BOOST_CHECK(device.ReportedRPM() == static_cast<uint16_t>(0));
	BOOST_REQUIRE(nullptr != Pump());
	BOOST_CHECK(Pump()->AuxillaryTraits.TryGet(Traits::PumpStatusTrait{}) == Kernel::PumpStatuses::Off);
}

BOOST_AUTO_TEST_CASE(ReplyOfADifferentPump_IsIgnored)
{
	harness.Replay({
		REQUEST_SPEED_2500,
		Build(OTHER_PUMP_ID, 0x44, { 0x00, 0x00, 0x20 }),
		SpeedReply(2048),
		REQUEST_WATTS,
		SpeedReply(3000),
		WattsReply(700)
	});

	BOOST_CHECK(!device.ReportedRPM().has_value());
	BOOST_CHECK(!device.ReportedWatts().has_value());
}

BOOST_AUTO_TEST_CASE(NoReplies_ClearTheReadings)
{
	harness.Replay({ REQUEST_SPEED_2500, SpeedReply(2500) });
	BOOST_REQUIRE(nullptr != Pump());

	device.RearmAtEpoch();
	Capabilities::Restartable::PollAll();

	BOOST_CHECK(Capabilities::CommsState::Lost == device.Comms());
	BOOST_CHECK(!device.ReportedRPM().has_value());
	BOOST_CHECK(!Pump()->AuxillaryTraits.TryGet(Traits::PumpReadingsTrait{}).has_value());
	BOOST_CHECK(Pump()->AuxillaryTraits.TryGet(Traits::PumpStatusTrait{}) == Kernel::PumpStatuses::Unknown);
}

BOOST_AUTO_TEST_SUITE_END()
