#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include <boost/test/unit_test.hpp>

#include "devices/capabilities/screen.h"
#include "jandy/devices/jandy_device_id.h"
#include "jandy/devices/jandy_device_types.h"
#include "kernel/auxillary_devices/auxillary_device.h"
#include "kernel/auxillary_devices/chlorinator_status.h"
#include "kernel/auxillary_devices/heater_status.h"
#include "kernel/auxillary_devices/pump_status.h"
#include "kernel/auxillary_traits/auxillary_traits_types.h"
#include "kernel/data_hub.h"
#include "kernel/hub_events/data_hub_config_event.h"
#include "kernel/hub_events/data_hub_config_event_button_state_change.h"

#include "support/onetouch_test_device.h"
#include "support/unit_test_hublocatorinjector.h"

using namespace AqualinkAutomate;
using namespace AqualinkAutomate::Devices;

//=============================================================================
// The Equipment Status LINE processors (devices/onetouch/onetouch_statusprocessors.cpp).
//
// PageProcessor_EquipmentStatus runs all nine line processors across every non-empty
// line of the page, so a test simply renders an "EQUIPMENT STATUS" screen carrying the
// rows of interest and asserts the resulting DataHub state. Each processor has three
// rejection arms - the two-character hint pre-filter, the full regex, and (for the
// value rows) the numeric conversion - plus the "ENA" vs bare-label status split.
//=============================================================================

namespace
{
	namespace ATT = Kernel::AuxillaryTraitsTypes;

	using TestDevice = Test::SeamedOneTouchDevice;

	struct StatusFixture : public Test::HubLocatorInjector
	{
		StatusFixture() :
			device_type(std::make_shared<JandyDeviceType>(JandyDeviceId(0x40))),
			data_hub(Find<Kernel::DataHub>()),
			device(device_type, *this, /*emulated*/ false)
		{
		}

		// Render an Equipment Status screen carrying 'rows' on lines 1..N (line 0 is the
		// title that routes the page to PageProcessor_EquipmentStatus) and run the page
		// processors over it, exactly as the Status frame at the end of a MessageLong burst
		// would.
		void ShowEquipmentStatus(const std::vector<std::string>& rows)
		{
			device.RenderScreenLineForTest(0, "EQUIPMENT STATUS");
			for (uint8_t line = 1; line < 12; ++line)
			{
				const std::size_t index = line - 1u;
				device.RenderScreenLineForTest(line, (index < rows.size()) ? rows[index] : std::string(16, ' '));
			}

			device.ScreenMode(Capabilities::ScreenModes::UpdateComplete);
			device.ProcessScreenUpdates();

			BOOST_REQUIRE(device.DisplayedPageType() == Utility::ScreenDataPageTypes::Page_EquipmentStatus);
		}

		// Render an Equipment ON/OFF screen with `rows` from its first line down.
		void ShowEquipmentOnOff(const std::vector<std::string>& rows)
		{
			for (uint8_t line = 0; line < 11; ++line)
			{
				device.RenderScreenLineForTest(line, (line < rows.size()) ? rows[line] : std::string(16, ' '));
			}
			device.RenderScreenLineForTest(11, "   ^^ More vv   ");

			device.ScreenMode(Capabilities::ScreenModes::UpdateComplete);
			device.ProcessScreenUpdates();

			BOOST_REQUIRE(device.DisplayedPageType() == Utility::ScreenDataPageTypes::Page_EquipmentOnOff);
		}

		std::optional<Kernel::HeaterStatuses> HeaterStatusOf(const std::string& label) const
		{
			for (const auto& heater : data_hub->Heaters())
			{
				auto heater_label = heater->AuxillaryTraits.TryGet(ATT::LabelTrait{});
				if (heater_label.has_value() && (heater_label.value() == label))
				{
					return heater->AuxillaryTraits.TryGet(ATT::HeaterStatusTrait{});
				}
			}
			return std::nullopt;
		}

		std::shared_ptr<JandyDeviceType> device_type;
		std::shared_ptr<Kernel::DataHub> data_hub;
		TestDevice device;
	};
}

BOOST_FIXTURE_TEST_SUITE(TestSuite_OneTouch_StatusProcessors, StatusFixture)

//=============================================================================
// Turning off. Equipment Status lists only running equipment, so "off" has to come from
// the Equipment ON/OFF page, or from several rounds of status pages without the line. The ON/OFF rows used to be dropped for a pump or heater that was
// already in the device graph: on a OneTouch-only system the pump then read Running forever.
//=============================================================================

// The panel shows its Equipment Status pages in turn, so a running pump is missing from most
// pages. Only several rounds without it mean that it is off (page texts from a recording).
BOOST_AUTO_TEST_CASE(EquipmentStatus_TurnsOffWhatHasLeftEveryPage)
{
	const std::vector<std::string> running{ "Filter Pump     ", "Pool Heat       ", "Spillway        " };
	const std::vector<std::string> stopped{ "Solar Heat   ENA" };
	const std::vector<std::string> chlorinator{ "AquaPure     40%", "Salt    2900 PPM" };

	for (int round = 0; round < 10; ++round)
	{
		ShowEquipmentStatus(running);
		ShowEquipmentStatus(chlorinator);
		BOOST_REQUIRE(data_hub->AnyFilterPumpRunning() == true);
		BOOST_REQUIRE(HeaterStatusOf("Pool Heat") == Kernel::HeaterStatuses::Heating);
	}

	ShowEquipmentStatus(stopped);
	ShowEquipmentStatus({});
	BOOST_CHECK(data_hub->AnyFilterPumpRunning() == true);   // One round could be a lost line.

	for (int round = 0; round < 2; ++round)
	{
		ShowEquipmentStatus(stopped);
		ShowEquipmentStatus({});
	}
	BOOST_CHECK(data_hub->AnyFilterPumpRunning() == false);
	BOOST_CHECK(HeaterStatusOf("Pool Heat") == Kernel::HeaterStatuses::Off);
	BOOST_CHECK(HeaterStatusOf("Solar Heat") == Kernel::HeaterStatuses::Enabled);

	ShowEquipmentStatus(running);
	BOOST_CHECK(data_hub->AnyFilterPumpRunning() == true);
	BOOST_CHECK(HeaterStatusOf("Pool Heat") == Kernel::HeaterStatuses::Heating);
}

BOOST_AUTO_TEST_CASE(EquipmentOnOff_UpdatesAPumpThatIsAlreadyKnown)
{
	std::vector<std::string> published;
	boost::signals2::scoped_connection connection = data_hub->ConfigUpdateSignal.connect([&published](const std::shared_ptr<Kernel::DataHub_ConfigEvent>& event)
	{
		if (auto change = std::dynamic_pointer_cast<Kernel::DataHub_ConfigEvent_ButtonStateChange>(event); change)
		{
			published.emplace_back(change->Status());
		}
	});

	ShowEquipmentStatus({ "  Filter Pump   " });
	BOOST_CHECK(data_hub->AnyFilterPumpRunning() == true);

	ShowEquipmentOnOff({ "Filter Pump  ***" });   // in transition: keep the last real state
	BOOST_CHECK(data_hub->AnyFilterPumpRunning() == true);

	ShowEquipmentOnOff({ "Filter Pump  OFF" });
	BOOST_CHECK(data_hub->AnyFilterPumpRunning() == false);

	ShowEquipmentOnOff({ "Filter Pump   ON" });
	BOOST_CHECK(data_hub->AnyFilterPumpRunning() == true);

	BOOST_CHECK_EQUAL(data_hub->Pumps().size(), 1);
	const std::vector<std::string> expected{ "Running", "Off", "Running" };
	BOOST_CHECK_EQUAL_COLLECTIONS(published.begin(), published.end(), expected.begin(), expected.end());
}

BOOST_AUTO_TEST_CASE(EquipmentOnOff_APumpInTransitionAfterHeating_IsAHeaterCooldown)
{
	ShowEquipmentStatus({ "  Filter Pump   " });
	ShowEquipmentOnOff({ "Filter Pump  ***" });
	BOOST_CHECK(!data_hub->HeaterCooldown().has_value());

	ShowEquipmentStatus({ "  Filter Pump   ", "   Pool Heat    " });
	ShowEquipmentOnOff({ "Filter Pump  ***" });
	BOOST_CHECK(data_hub->HeaterCooldown().has_value());

	ShowEquipmentOnOff({ "Filter Pump  OFF" });
	BOOST_CHECK(!data_hub->HeaterCooldown().has_value());
}

BOOST_AUTO_TEST_CASE(EquipmentOnOff_TurnsAHeaterOffButDoesNotHideThatItIsHeating)
{
	ShowEquipmentStatus({ "   Pool Heat    " });
	BOOST_CHECK(HeaterStatusOf("Pool Heat") == Kernel::HeaterStatuses::Heating);

	ShowEquipmentOnOff({ "Filter Pump   ON", "Pool Heat    ENA" });
	BOOST_CHECK(HeaterStatusOf("Pool Heat") == Kernel::HeaterStatuses::Heating);

	ShowEquipmentOnOff({ "Filter Pump   ON", "Pool Heat    OFF" });
	BOOST_CHECK(HeaterStatusOf("Pool Heat") == Kernel::HeaterStatuses::Off);
}

//=============================================================================
// StatusProcessor_SolarHeat
//=============================================================================

BOOST_AUTO_TEST_CASE(SolarHeat_BareLabel_CreatesHeaterAndReportsHeating)
{
	ShowEquipmentStatus({ "Solar Heat      " });

	auto status = HeaterStatusOf("Solar Heat");
	BOOST_REQUIRE(status.has_value());
	BOOST_CHECK(status.value() == Kernel::HeaterStatuses::Heating);
}

BOOST_AUTO_TEST_CASE(SolarHeat_EnaSuffix_ReportsEnabled)
{
	ShowEquipmentStatus({ "Solar Heat   ENA" });

	auto status = HeaterStatusOf("Solar Heat");
	BOOST_REQUIRE(status.has_value());
	BOOST_CHECK(status.value() == Kernel::HeaterStatuses::Enabled);
}

BOOST_AUTO_TEST_CASE(SolarHeat_HintMatchesButRegexDoesNot_CreatesNothing)
{
	// "So..." passes the two-character hint pre-filter but is not a solar-heat row.
	ShowEquipmentStatus({ "Solar Heater 12 " });

	BOOST_CHECK(!HeaterStatusOf("Solar Heat").has_value());
	BOOST_CHECK(data_hub->Heaters().empty());
}

//=============================================================================
// StatusProcessor_HeatPump
//=============================================================================

BOOST_AUTO_TEST_CASE(HeatPump_BareLabel_CreatesHeaterAndReportsHeating)
{
	ShowEquipmentStatus({ "Heat Pump       " });

	auto status = HeaterStatusOf("Heat Pump");
	BOOST_REQUIRE(status.has_value());
	BOOST_CHECK(status.value() == Kernel::HeaterStatuses::Heating);
}

BOOST_AUTO_TEST_CASE(HeatPump_EnaSuffix_ReportsEnabled)
{
	ShowEquipmentStatus({ "Heat Pump    ENA" });

	auto status = HeaterStatusOf("Heat Pump");
	BOOST_REQUIRE(status.has_value());
	BOOST_CHECK(status.value() == Kernel::HeaterStatuses::Enabled);
}

BOOST_AUTO_TEST_CASE(HeatPump_HintMatchesButRegexDoesNot_CreatesNothing)
{
	ShowEquipmentStatus({ "Heat  Pumping   " });

	BOOST_CHECK(!HeaterStatusOf("Heat Pump").has_value());
	BOOST_CHECK(data_hub->Heaters().empty());
}

//=============================================================================
// StatusProcessor_Chiller
//=============================================================================

BOOST_AUTO_TEST_CASE(Chiller_BareLabel_CreatesChillerAndReportsHeating)
{
	ShowEquipmentStatus({ "Chiller         " });

	// The chiller is modelled as a heater device carrying the "ChillerCooling" label.
	auto status = HeaterStatusOf("ChillerCooling");
	BOOST_REQUIRE(status.has_value());
	BOOST_CHECK(status.value() == Kernel::HeaterStatuses::Heating);
}

BOOST_AUTO_TEST_CASE(Chiller_EnaSuffix_ReportsEnabled)
{
	ShowEquipmentStatus({ "Chiller      ENA" });

	auto status = HeaterStatusOf("ChillerCooling");
	BOOST_REQUIRE(status.has_value());
	BOOST_CHECK(status.value() == Kernel::HeaterStatuses::Enabled);
}

//=============================================================================
// StatusProcessor_PoolHeat / StatusProcessor_SpaHeat
//=============================================================================

BOOST_AUTO_TEST_CASE(PoolAndSpaHeat_BareLabels_ReportHeating)
{
	ShowEquipmentStatus({ "Pool Heat       ", "Spa Heat        " });

	auto pool = HeaterStatusOf("Pool Heat");
	BOOST_REQUIRE(pool.has_value());
	BOOST_CHECK(pool.value() == Kernel::HeaterStatuses::Heating);

	auto spa = HeaterStatusOf("Spa Heat");
	BOOST_REQUIRE(spa.has_value());
	BOOST_CHECK(spa.value() == Kernel::HeaterStatuses::Heating);
}

BOOST_AUTO_TEST_CASE(PoolAndSpaHeat_HintMatchesButRegexDoesNot_CreatesNothing)
{
	ShowEquipmentStatus({ "Pool Heating    ", "Spa Heating     " });

	BOOST_CHECK(!HeaterStatusOf("Pool Heat").has_value());
	BOOST_CHECK(!HeaterStatusOf("Spa Heat").has_value());
	BOOST_CHECK(data_hub->Heaters().empty());
}

//=============================================================================
// StatusProcessor_FilterPump
//=============================================================================

BOOST_AUTO_TEST_CASE(FilterPump_MatchingLine_CreatesPumpAndReportsRunning)
{
	ShowEquipmentStatus({ "Filter Pump     " });

	auto pumps = data_hub->FilterPumps();
	BOOST_REQUIRE_EQUAL(pumps.size(), 1u);

	auto pump_status = pumps.front()->AuxillaryTraits.TryGet(ATT::PumpStatusTrait{});
	BOOST_REQUIRE(pump_status.has_value());
	BOOST_CHECK(pump_status.value() == Kernel::PumpStatuses::Running);
}

BOOST_AUTO_TEST_CASE(FilterPump_CacheRestoredUntypedDevice_IsAdoptedAndReportsRunning)
{
	// Reproduces the Home Assistant add-on's state after an equipment-cache restore: a Pump
	// labelled "Filter Pump" carrying only type + label (the cache persists nothing else), so it
	// has no PumpTypeTrait and DataHub::FilterPumps() cannot see it. The processor used to
	// conclude "no pump", build a replacement, have the device graph reject it as a duplicate
	// (same type + label), and then update an empty list -- so the pump's status was never set
	// ("pump disabled" while the panel listed it as running).
	auto restored = std::make_shared<Kernel::AuxillaryDevice>();
	restored->AuxillaryTraits.Set(ATT::AuxillaryTypeTrait{}, ATT::AuxillaryTypes::Pump);
	restored->AuxillaryTraits.Set(ATT::LabelTrait{}, std::string{ "Filter Pump" });
	data_hub->Devices.Add(restored);
	BOOST_REQUIRE(data_hub->FilterPumps().empty());

	ShowEquipmentStatus({ "Filter Pump     " });

	// Exactly one pump device -- the restored one, now adopted -- and its status was applied.
	BOOST_CHECK_EQUAL(data_hub->Pumps().size(), 1u);
	auto pumps = data_hub->FilterPumps();
	BOOST_REQUIRE_EQUAL(pumps.size(), 1u);
	BOOST_CHECK(pumps.front().get() == restored.get());

	auto pump_status = restored->AuxillaryTraits.TryGet(ATT::PumpStatusTrait{});
	BOOST_REQUIRE(pump_status.has_value());
	BOOST_CHECK(pump_status.value() == Kernel::PumpStatuses::Running);
}

BOOST_AUTO_TEST_CASE(FilterPump_HintMatchesButRegexDoesNot_CreatesNothing)
{
	// "Fi..." passes the hint filter; the full-line regex rejects it.
	ShowEquipmentStatus({ "Filter Pumping  " });

	BOOST_CHECK(data_hub->FilterPumps().empty());
}

//=============================================================================
// StatusProcessor_AquaPurePercentage / StatusProcessor_SaltLevelPPM value rejection
//=============================================================================

BOOST_AUTO_TEST_CASE(AquaPurePercentage_OutOfRangeValue_IsRejected)
{
	// The row passes the "aq" hint but 150 is not a 1-2 digit value (nor exactly 100),
	// so the line is rejected outright rather than producing a nonsense duty cycle.
	ShowEquipmentStatus({ "AquaPure    150%" });

	BOOST_CHECK(data_hub->Chlorinators().empty());
}

BOOST_AUTO_TEST_CASE(SaltLevelPPM_OutOfRangeValue_IsRejected)
{
	// Five digits exceeds the {1,4} the salt row permits: no salt level is published.
	ShowEquipmentStatus({ "Salt  12345 PPM " });

	BOOST_CHECK_EQUAL(data_hub->SaltLevel().value(), 0.0);
}

//=============================================================================
// StatusProcessor_CheckAquaPure
//=============================================================================

BOOST_AUTO_TEST_CASE(CheckAquaPure_HintMatchesButRegexDoesNot_LeavesHealthAlone)
{
	// A "Ch..." row that is not the "Check AquaPure" alert must not flag the chlorinator.
	ShowEquipmentStatus({ "Chemistry OK    " });

	BOOST_CHECK(data_hub->Chlorinators().empty());
}

BOOST_AUTO_TEST_CASE(CheckAquaPure_AlertLine_CreatesChlorinatorWithGeneralFault)
{
	ShowEquipmentStatus({ "Check AquaPure  " });

	auto chlorinators = data_hub->Chlorinators();
	BOOST_REQUIRE_EQUAL(chlorinators.size(), 1u);

	auto health = chlorinators.front()->AuxillaryTraits.TryGet(ATT::ChlorinatorHealthTrait{});
	BOOST_REQUIRE(health.has_value());
	BOOST_CHECK(health.value() == Kernel::ChlorinatorHealth::GeneralFault);
}

BOOST_AUTO_TEST_SUITE_END()
