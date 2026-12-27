#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include <boost/test/unit_test.hpp>

#include "kernel/auxillary_devices/auxillary_device.h"
#include "kernel/auxillary_traits/auxillary_traits_types.h"
#include "kernel/data_hub.h"

#include "jandy/devices/iaq_device.h"
#include "jandy/devices/jandy_device_id.h"
#include "jandy/devices/jandy_device_types.h"
#include "pentair/devices/pentair_device_id.h"
#include "pentair/devices/pentair_vsp_pump_device.h"

#include "support/unit_test_loadfixture.h"
#include "support/unit_test_mockreplayharness.h"

using namespace AqualinkAutomate;
using namespace AqualinkAutomate::Kernel::AuxillaryTraitsTypes;

//=============================================================================
// A recording of an RS-4 Combo REV T.2 with a Pentair IntelliFlo VS (issue 257).
// The pump starts and primes at 3450 RPM, goes to the 2500 RPM that the panel
// asks for, and later stops for a changeover to the spa.
//=============================================================================

namespace
{
	constexpr uint8_t AQUALINK_TOUCH_ID{ 0x33 };
	constexpr uint8_t PUMP_ID{ 0x60 };

	// The size of the reads; frames of both makes are split between them.
	constexpr std::size_t READ_SIZE{ 64 };

	void AddSavedDevice(Kernel::DataHub& data_hub, AuxillaryTypes type, const std::string& label)
	{
		// As the equipment cache restores it: a type and a label, and no status.
		data_hub.Devices.Add(std::make_shared<Kernel::AuxillaryDevice>(type, label));
	}
}

BOOST_AUTO_TEST_SUITE(TestSuite_Integration_Flow_PentairPump)

BOOST_AUTO_TEST_CASE(Replay_Rs4Recording_GivesThePumpReadings_AndRemovesSavedEntries)
{
	Test::MockReplayHarness harness;
	auto data_hub = harness.DataHub();

	// Version 0.17.0-beta.2 could save these two for this panel.
	AddSavedDevice(*data_hub, AuxillaryTypes::Pump, "Booster Pump");
	AddSavedDevice(*data_hub, AuxillaryTypes::Heater, "Solar Heat");

	Devices::IAQDevice touch(std::make_shared<Devices::JandyDeviceType>(Devices::JandyDeviceId(AQUALINK_TOUCH_ID)), harness.HubLocatorRef(), /*is_emulated=*/false);
	auto& pump = harness.AddDevice<Pentair::Devices::PentairVSPPumpDevice>(std::make_shared<Pentair::Devices::PentairDeviceId>(PUMP_ID));

	const auto bytes = Test::LoadFixture("fixtures/pentair_intelliflo_rs4.cap");
	BOOST_REQUIRE(!bytes.empty());

	std::vector<uint16_t> speeds;
	uint16_t watts_at_2500{ 0 };
	for (std::size_t at = 0; at < bytes.size(); at += READ_SIZE)
	{
		const auto last = std::min(bytes.size(), at + READ_SIZE);
		harness.Replay(std::vector<uint8_t>(bytes.begin() + static_cast<std::ptrdiff_t>(at), bytes.begin() + static_cast<std::ptrdiff_t>(last)));

		const auto rpm = pump.ReportedRPM().first;
		if (speeds.empty() || (speeds.back() != rpm))
		{
			speeds.push_back(rpm);
		}
		if ((2500 == rpm) && (0 == watts_at_2500))
		{
			watts_at_2500 = pump.ReportedWatts().first;
		}
	}

	BOOST_CHECK_EQUAL(harness.StatisticsHub()->MessageErrors.ChecksumFailures, 0u);

	// 3450 RPM is the priming speed of the pump, and not a decoding fault. The pump stops
	// between the two attempts, and only its power answers show that.
	const std::vector<uint16_t> expected{ 0, 1731, 3450, 0, 1800, 3450, 2500 };
	BOOST_REQUIRE_GE(speeds.size(), expected.size());
	BOOST_CHECK_EQUAL_COLLECTIONS(speeds.begin(), speeds.begin() + static_cast<std::ptrdiff_t>(expected.size()), expected.begin(), expected.end());
	BOOST_CHECK_EQUAL(watts_at_2500, 854u);

	// One relay has the name "Booster Pump", and the panel reports no solar heater.
	const auto boosters = data_hub->Devices.FindByLabel("Booster Pump");
	BOOST_REQUIRE_EQUAL(boosters.size(), 1u);
	BOOST_CHECK(AuxillaryTypes::Auxillary == boosters.front()->AuxillaryTraits.TryGet(AuxillaryTypeTrait{}));
	BOOST_CHECK(data_hub->Devices.FindByLabel("Solar Heat").empty());
	BOOST_CHECK_EQUAL(data_hub->Devices.FindByLabel("Pool Heat").size(), 1u);
}

BOOST_AUTO_TEST_SUITE_END()
