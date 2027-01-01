#include <chrono>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include <boost/test/unit_test.hpp>
#include <nlohmann/json.hpp>

#include "devices/capabilities/restartable.h"
#include "http/json/json_data_hub.h"
#include "http/websocket_event.h"
#include "http/websocket_event_types.h"
#include "jandy/devices/jandy_device_id.h"
#include "jandy/devices/jandy_device_types.h"
#include "jandy/devices/laminar_controller_device.h"
#include "jandy/messages/jandy_message_ids.h"
#include "kernel/auxillary_devices/auxillary_device.h"
#include "kernel/auxillary_devices/auxillary_status.h"
#include "kernel/auxillary_traits/auxillary_traits_types.h"
#include "kernel/data_hub.h"
#include "kernel/hub_events/data_hub_config_event.h"

#include "support/unit_test_mockreplayharness.h"
#include "support/unit_test_protocolmessagebuilder.h"

using namespace AqualinkAutomate;
using namespace AqualinkAutomate::Devices;
using namespace AqualinkAutomate::Kernel::AuxillaryTraitsTypes;

// The messages are those that the panel sent to the LPC4 training emulator (docs/alwin32/lpc4-remaux.md).

namespace
{
	constexpr uint8_t LAMINAR{ 0x90 };
	constexpr uint8_t CHLORINATOR{ 0x50 };

	// Pins Now() to the epoch, so that PollAll() finds the deadline in the past.
	struct TestLaminarController : public LaminarControllerDevice
	{
		using LaminarControllerDevice::LaminarControllerDevice;
		std::chrono::steady_clock::time_point Now() const override { return std::chrono::steady_clock::time_point{}; }
		void RearmAtEpoch() { Kick(); }
	};

	struct LaminarFixture
	{
		Test::MockReplayHarness Harness;
		TestLaminarController Device{ std::make_shared<JandyDeviceType>(JandyDeviceId(LAMINAR)), Harness.HubLocatorRef() };

		void Send(uint8_t address, uint8_t pattern)
		{
			Harness.Replay(Test::MessageBuilder::CreateValidChecksummedMessage(address, static_cast<uint8_t>(Messages::JandyMessageIds::AQUARITE_Percent), { pattern }));
		}

		nlohmann::json Entry()
		{
			const auto lights = Harness.DataHub()->Lights();
			BOOST_REQUIRE_EQUAL(lights.size(), 1u);
			return nlohmann::json(*lights.front());
		}
	};
}

BOOST_FIXTURE_TEST_SUITE(TestSuite_Devices_LaminarController, LaminarFixture)

BOOST_AUTO_TEST_CASE(EachPattern_IsShown)
{
	const std::vector<std::string> names{ "NoPulse", "TimedSlow", "TimedMedium", "TimedFast", "RandomGroup", "RandomSingle", "PatternSlow", "PatternFast" };

	for (uint8_t pattern = 0; pattern < names.size(); ++pattern)
	{
		Send(LAMINAR, pattern);

		const auto entry = Entry();
		BOOST_CHECK_EQUAL(entry.at("light_type").get<std::string>(), "Laminar");
		BOOST_CHECK_EQUAL(entry.at("light_pattern").get<std::string>(), names[pattern]);
		BOOST_CHECK_EQUAL(Device.DescribeDiagnostics()["readings"]["light_pattern"].get<std::string>(), names[pattern]);
		BOOST_CHECK(entry.at("light_patterns").get<std::vector<std::string>>() == names);
		BOOST_CHECK(!entry.contains("brightness_percent"));

		const auto status = Harness.DataHub()->Lights().front()->AuxillaryTraits.TryGet(AuxillaryStatusTrait{});
		BOOST_CHECK(status == ((0 == pattern) ? Kernel::AuxillaryStatuses::Off : Kernel::AuxillaryStatuses::On));
	}
}

BOOST_AUTO_TEST_CASE(OtherMessages_AreIgnored)
{
	Send(CHLORINATOR, 3);
	Send(LAMINAR, 8);

	BOOST_CHECK(!Device.Pattern().has_value());
	BOOST_CHECK(Device.DescribeDiagnostics().is_null());
	BOOST_CHECK(Harness.DataHub()->Lights().empty());
}

BOOST_AUTO_TEST_CASE(Change_IsAnnouncedOnce)
{
	std::vector<nlohmann::json> updates;
	Harness.DataHub()->ConfigUpdateSignal.connect([&updates](const std::shared_ptr<Kernel::DataHub_ConfigEvent>& event)
	{
		if (Kernel::Hub_EventTypes::Light == event->Type())
		{
			const HTTP::WebSocket_Event ws_event(event);
			BOOST_CHECK(HTTP::WebSocket_EventTypes::LightUpdate == ws_event.Type());
			updates.push_back(event->ToJSON());
		}
	});

	// The panel repeats the pattern about every 3 seconds.
	for (const uint8_t pattern : { 1, 1, 1, 6, 6 })
	{
		Send(LAMINAR, pattern);
	}

	BOOST_REQUIRE_EQUAL(updates.size(), 2u);
	BOOST_CHECK_EQUAL(updates[0].at("light_pattern").get<std::string>(), "TimedSlow");
	BOOST_CHECK_EQUAL(updates[1].at("light_pattern").get<std::string>(), "PatternSlow");
	BOOST_CHECK_EQUAL(updates[1].at("label").get<std::string>(), "Laminar Pulse");
}

BOOST_AUTO_TEST_CASE(SilentPanel_PatternIsNotKnown)
{
	Send(LAMINAR, 2);
	Device.RearmAtEpoch();
	BOOST_CHECK_NO_THROW(Devices::Capabilities::Restartable::PollAll());

	BOOST_CHECK(!Device.Pattern().has_value());
	BOOST_CHECK(Entry().at("light_pattern").is_null());
	BOOST_CHECK(Harness.DataHub()->Lights().front()->AuxillaryTraits.TryGet(AuxillaryStatusTrait{}) == Kernel::AuxillaryStatuses::Unknown);
}

BOOST_AUTO_TEST_SUITE_END()
