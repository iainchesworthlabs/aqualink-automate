#include <chrono>
#include <cstdint>
#include <memory>
#include <vector>

#include <boost/test/unit_test.hpp>

#include "kernel/auxillary_devices/auxillary_device.h"
#include "kernel/auxillary_devices/auxillary_status.h"
#include "kernel/auxillary_traits/auxillary_traits_types.h"
#include "kernel/data_hub.h"

#include "devices/capabilities/restartable.h"
#include "jandy/auxillaries/jandy_auxillary_id.h"
#include "jandy/auxillaries/jandy_auxillary_status.h"
#include "jandy/devices/jandy_device_id.h"
#include "jandy/devices/jandy_device_types.h"
#include "jandy/devices/lights_device.h"
#include "jandy/factories/jandy_auxillary_factory.h"
#include "jandy/messages/jandy_message_ids.h"
#include "jandy/messages/light/light_message_status.h"

#include "support/unit_test_hublocatorinjector.h"
#include "support/unit_test_mockreplayharness.h"
#include "support/unit_test_protocolmessagebuilder.h"

using namespace AqualinkAutomate;
using namespace AqualinkAutomate::Devices;
using namespace AqualinkAutomate::Kernel::AuxillaryTraitsTypes;

namespace
{
	constexpr uint8_t LIGHT_DEVICE_ID = 0xF0;
	constexpr uint8_t OTHER_LIGHT_DEVICE_ID = 0xF1;

	void Poll(Test::MockReplayHarness& harness, uint8_t address)
	{
		harness.Replay(Test::MessageBuilder::CreateValidChecksummedMessage(address, static_cast<uint8_t>(Messages::JandyMessageIds::IAQ_Poll), { 0x00 }));
	}

	void Reply(Test::MockReplayHarness& harness, bool is_on, uint8_t brightness)
	{
		std::vector<uint8_t> payload(45, 0x00);
		payload[Messages::LightMessage_Status::Index_Brightness - 4] = brightness;
		payload[Messages::LightMessage_Status::Index_State - 4] = is_on ? 0x81 : 0x01;
		harness.Replay(Test::MessageBuilder::CreateValidChecksummedMessage(0x00, static_cast<uint8_t>(Messages::LightMessage_Status::REPLY_ID), payload));
	}
}

BOOST_AUTO_TEST_SUITE(TestSuite_Devices_Lights)

BOOST_AUTO_TEST_CASE(Replay_ReplyToOurPoll_ReachesTheDataHub)
{
	Test::MockReplayHarness harness;
	auto& device = harness.AddDevice<LightsDevice>(std::make_shared<JandyDeviceType>(JandyDeviceId(LIGHT_DEVICE_ID)));

	Poll(harness, LIGHT_DEVICE_ID);
	Reply(harness, true, 100);

	BOOST_TEST(harness.StatisticsHub()->MessageErrors.ChecksumFailures == 0u);
	BOOST_CHECK(device.IsOn());
	BOOST_CHECK_EQUAL(device.Brightness().first, 100);
	BOOST_CHECK_EQUAL(device.DescribeReadings().dump(), R"({"brightness_percent":100,"on":true})");

	const auto lights = harness.DataHub()->Lights();
	BOOST_REQUIRE_EQUAL(lights.size(), 1u);
	BOOST_CHECK(lights.front()->AuxillaryTraits.TryGet(AuxillaryStatusTrait{}) == Kernel::AuxillaryStatuses::On);
	BOOST_CHECK(lights.front()->AuxillaryTraits.TryGet(LightDescriptionTrait{})->BrightnessPercent == uint8_t{ 100 });

	Poll(harness, LIGHT_DEVICE_ID);
	Reply(harness, false, 25);

	BOOST_CHECK(device.LightState().first == Messages::LightStates::Off);
	BOOST_REQUIRE_EQUAL(harness.DataHub()->Lights().size(), 1u);
	BOOST_CHECK(lights.front()->AuxillaryTraits.TryGet(AuxillaryStatusTrait{}) == Kernel::AuxillaryStatuses::Off);
	BOOST_CHECK(lights.front()->AuxillaryTraits.TryGet(LightDescriptionTrait{})->BrightnessPercent == uint8_t{ 25 });
}

// A reply does not say which light sent it.
BOOST_AUTO_TEST_CASE(Replay_ReplyOfADifferentLight_IsIgnored)
{
	Test::MockReplayHarness harness;
	auto& device = harness.AddDevice<LightsDevice>(std::make_shared<JandyDeviceType>(JandyDeviceId(LIGHT_DEVICE_ID)));

	Reply(harness, true, 100);
	Poll(harness, LIGHT_DEVICE_ID);
	Poll(harness, OTHER_LIGHT_DEVICE_ID);
	Reply(harness, true, 100);

	BOOST_CHECK(device.LightState().first == Messages::LightStates::Unknown);
	BOOST_CHECK(harness.DataHub()->Lights().empty());
}

//-----------------------------------------------------------------------------
// Watchdog timeout path.
//
// WatchdogTimeoutOccurred() is a private override, so it is driven through the
// public Restartable::PollAll() sweep.  The test subclass pins Now() to the
// steady-clock epoch and RearmAtEpoch() re-kicks the watchdog once that override
// is live (m_LastKick -> epoch), while PollAll() reads the REAL clock, so the
// deadline is always past and the sweep fires the device's real timeout handler.
//-----------------------------------------------------------------------------
namespace
{
	struct TestLightsDevice : public LightsDevice
	{
		using LightsDevice::LightsDevice;
		std::chrono::steady_clock::time_point Now() const override
		{
			return std::chrono::steady_clock::time_point{};
		}
		// The base ctor arms the watchdog before this override is live, so re-kick once
		// the override is active to move the deadline back to the epoch.
		void RearmAtEpoch() { Kick(); }
	};
}

// Timeout with a light already present in the DataHub: the found light has its
// status trait reset to Unknown (the "lost comms" reflection).
BOOST_AUTO_TEST_CASE(WatchdogTimeout_WithKnownLight_ResetsStatusToUnknown)
{
	Test::MockReplayHarness harness;

	auto device_id = std::make_shared<JandyDeviceType>(JandyDeviceId(LIGHT_DEVICE_ID));
	auto device = std::make_shared<TestLightsDevice>(device_id, harness.HubLocatorRef());

	// A status both connects the device's decode and creates the light so
	// the timeout handler's "found by label" branch is exercised.
	Poll(harness, LIGHT_DEVICE_ID);
	Reply(harness, true, 100);

	auto lights = harness.DataHub()->Lights();
	BOOST_REQUIRE_EQUAL(lights.size(), 1u);
	{
		auto status_trait = lights.front()->AuxillaryTraits.TryGet(AuxillaryStatusTrait{});
		BOOST_REQUIRE(status_trait.has_value());
		BOOST_CHECK(status_trait.value() == Kernel::AuxillaryStatuses::On);
	}

	// Sweep the watchdog; the device's timeout fires and reflects lost comms.
	device->RearmAtEpoch();
	Devices::Capabilities::Restartable::PollAll();

	auto status_trait = lights.front()->AuxillaryTraits.TryGet(AuxillaryStatusTrait{});
	BOOST_REQUIRE(status_trait.has_value());
	BOOST_CHECK(status_trait.value() == Kernel::AuxillaryStatuses::Unknown);
}

// Timeout with NO light present: the handler must not throw when FindByLabel is
// empty (the early-return-after-empty branch).
BOOST_AUTO_TEST_CASE(WatchdogTimeout_WithNoLight_DoesNotThrow)
{
	Test::HubLocatorInjector hub_locator;

	auto device_id = std::make_shared<JandyDeviceType>(JandyDeviceId(LIGHT_DEVICE_ID));
	auto device = std::make_shared<TestLightsDevice>(device_id, hub_locator);
	device->RearmAtEpoch();

	BOOST_CHECK_NO_THROW(Devices::Capabilities::Restartable::PollAll());
}

//-----------------------------------------------------------------------------
// A light is linked to its operator-named relay once that relay is discovered.
//-----------------------------------------------------------------------------
BOOST_AUTO_TEST_CASE(Replay_DrivingRelay_LinkedOnceDiscovered)
{
	Test::MockReplayHarness harness;

	LightsDevice device(std::make_shared<JandyDeviceType>(JandyDeviceId(LIGHT_DEVICE_ID)), harness.HubLocatorRef(), Auxillaries::JandyAuxillaryIds::Aux_3);

	Poll(harness, LIGHT_DEVICE_ID);
	Reply(harness, true, 100);
	auto lights = harness.DataHub()->Lights();
	BOOST_REQUIRE_EQUAL(lights.size(), 1u);
	BOOST_CHECK(!lights.front()->AuxillaryTraits.Has(DrivingRelayTrait{}));

	auto relay = Factory::JandyAuxillaryFactory::Instance().SerialAdapterDevice_CreateDevice(Auxillaries::JandyAuxillaryIds::Aux_3, Auxillaries::JandyAuxillaryStatuses::On);
	BOOST_REQUIRE(relay.has_value());
	harness.DataHub()->Devices.Add(relay.value());

	Poll(harness, LIGHT_DEVICE_ID);
	Reply(harness, true, 100);
	const auto linked = lights.front()->AuxillaryTraits.TryGet(DrivingRelayTrait{});
	BOOST_REQUIRE(linked.has_value());
	BOOST_CHECK(linked.value() == Auxillaries::AuxStableId(Auxillaries::JandyAuxillaryIds::Aux_3));
}

BOOST_AUTO_TEST_SUITE_END()
