#include <chrono>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include <boost/test/unit_test.hpp>
#include <nlohmann/json.hpp>

#include "http/json/json_data_hub.h"
#include "kernel/auxillary_devices/auxillary_device.h"
#include "kernel/auxillary_devices/pump_readings.h"
#include "kernel/auxillary_traits/auxillary_traits_types.h"
#include "kernel/data_hub.h"
#include "kernel/hub_events/data_hub_config_event.h"
#include "kernel/hub_events/data_hub_config_event_pump_readings.h"

using namespace AqualinkAutomate;
using namespace AqualinkAutomate::Kernel;
using namespace AqualinkAutomate::Kernel::AuxillaryTraitsTypes;

namespace
{
	const std::chrono::system_clock::time_point T0{ std::chrono::seconds(1'700'000'000) };

	PumpReadings MakeReadings(uint16_t rpm, uint16_t watts, double gpm, std::chrono::system_clock::time_point at = T0)
	{
		return PumpReadings{ .RPM = rpm, .PowerWatts = watts, .Flow = FlowRate(gpm * Units::gpm), .UpdatedAt = at };
	}

	std::shared_ptr<AuxillaryDevice> MakePump(PumpSpeeds speed)
	{
		auto pump = std::make_shared<AuxillaryDevice>();
		pump->AuxillaryTraits.Set(AuxillaryTypeTrait{}, AuxillaryTypes::Pump);
		pump->AuxillaryTraits.Set(LabelTrait{}, std::string{ "Main Pump" });
		pump->AuxillaryTraits.Set(PumpStatusTrait{}, PumpStatuses::Running);
		pump->AuxillaryTraits.Set(PumpSpeedTrait{}, speed);
		return pump;
	}

	struct PumpEventFixture
	{
		PumpEventFixture()
		{
			Hub.ConfigUpdateSignal.connect([this](const std::shared_ptr<DataHub_ConfigEvent>& event)
			{
				if (auto pump_event = std::dynamic_pointer_cast<DataHub_ConfigEvent_PumpReadings>(event); nullptr != pump_event)
				{
					Events.push_back(pump_event);
				}
			});
		}

		DataHub Hub;
		std::shared_ptr<AuxillaryDevice> Pump{ MakePump(PumpSpeeds::VariableSpeed) };
		std::vector<std::shared_ptr<DataHub_ConfigEvent_PumpReadings>> Events;
	};
}

BOOST_FIXTURE_TEST_SUITE(DataHub_PumpReadings_TestSuite, PumpEventFixture)

BOOST_AUTO_TEST_CASE(EventIsSentOnlyWhenAValueChanges)
{
	Hub.UpdatePumpReadings(Pump, MakeReadings(2750, 1456, 60));
	BOOST_REQUIRE_EQUAL(Events.size(), 1u);
	BOOST_CHECK(Events.front()->DeviceId() == Pump->Id());
	BOOST_CHECK_EQUAL(Events.front()->Label(), "Main Pump");

	// The same values a few seconds later: no event, but the stored time moves on.
	const auto later = T0 + std::chrono::seconds(5);
	Hub.UpdatePumpReadings(Pump, MakeReadings(2750, 1456, 60, later));
	BOOST_CHECK_EQUAL(Events.size(), 1u);
	BOOST_CHECK(Pump->AuxillaryTraits.TryGet(PumpReadingsTrait{})->UpdatedAt == later);

	Hub.UpdatePumpReadings(Pump, MakeReadings(2750, 1460, 60, later));
	BOOST_CHECK_EQUAL(Events.size(), 2u);
}

BOOST_AUTO_TEST_CASE(LosingThePumpClearsTheReadingsOnce)
{
	Hub.UpdatePumpReadings(Pump, MakeReadings(2750, 1456, 60));
	Hub.UpdatePumpReadings(Pump, std::nullopt);
	Hub.UpdatePumpReadings(Pump, std::nullopt);

	BOOST_CHECK(!Pump->AuxillaryTraits.Has(PumpReadingsTrait{}));
	BOOST_REQUIRE_EQUAL(Events.size(), 2u);

	const auto payload = Events.back()->ToJSON();
	BOOST_CHECK(payload.at("rpm").is_null());
	BOOST_CHECK(payload.at("power_watts").is_null());
	BOOST_CHECK(payload.at("flow_gpm").is_null());
	BOOST_CHECK(payload.at("readings_last_updated").is_null());
}

BOOST_AUTO_TEST_CASE(DeviceJson_CarriesReadings)
{
	Hub.UpdatePumpReadings(Pump, MakeReadings(2750, 1456, 60));

	const nlohmann::json j = *Pump;
	BOOST_CHECK_EQUAL(j.at("rpm").get<int>(), 2750);
	BOOST_CHECK_EQUAL(j.at("power_watts").get<int>(), 1456);
	// The flow is stored in litres; it must still read as a clean 60.
	BOOST_CHECK_EQUAL(j.at("flow_gpm").dump(), "60.0");
	BOOST_CHECK_EQUAL(j.at("readings_last_updated").get<std::int64_t>(), 1'700'000'000);
}

BOOST_AUTO_TEST_CASE(DeviceJson_StoppedPumpReportsZeroNotNull)
{
	Hub.UpdatePumpReadings(Pump, MakeReadings(0, 0, 0));

	const nlohmann::json j = *Pump;
	BOOST_CHECK_EQUAL(j.at("rpm").get<int>(), 0);
	BOOST_CHECK_EQUAL(j.at("power_watts").get<int>(), 0);
}

BOOST_AUTO_TEST_CASE(DeviceJson_VariableSpeedPumpWithoutReadings_SendsNulls)
{
	const nlohmann::json j = *Pump;
	BOOST_CHECK(j.at("rpm").is_null());
	BOOST_CHECK(j.at("readings_last_updated").is_null());
}

BOOST_AUTO_TEST_CASE(DeviceJson_QuantityThePumpDoesNotReport_IsNull)
{
	Hub.UpdatePumpReadings(Pump, PumpReadings{ .RPM = uint16_t{ 1200 }, .PowerWatts = std::nullopt, .Flow = std::nullopt, .UpdatedAt = T0 });

	const nlohmann::json j = *Pump;
	BOOST_CHECK_EQUAL(j.at("rpm").get<int>(), 1200);
	BOOST_CHECK(j.at("power_watts").is_null());
	BOOST_CHECK(j.at("flow_gpm").is_null());
}

BOOST_AUTO_TEST_CASE(DeviceJson_OtherPumps_HaveNoReadingFields)
{
	const nlohmann::json j = *MakePump(PumpSpeeds::Unknown);
	BOOST_CHECK(!j.contains("rpm"));
	BOOST_CHECK(!j.contains("readings_last_updated"));
}

BOOST_AUTO_TEST_SUITE_END()
