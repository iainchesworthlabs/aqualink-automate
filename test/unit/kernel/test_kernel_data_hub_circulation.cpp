#include <chrono>
#include <memory>
#include <string>
#include <vector>

#include <boost/test/unit_test.hpp>

#include "kernel/auxillary_devices/auxillary_device.h"
#include "kernel/auxillary_traits/auxillary_traits_types.h"
#include "kernel/body_of_water_ids.h"
#include "kernel/circulation.h"
#include "kernel/data_hub.h"
#include "kernel/hub_events/data_hub_config_event.h"
#include "kernel/hub_events/data_hub_config_event_circulation.h"
#include "kernel/hub_events/hub_eventtypes.h"
#include "kernel/panel_activity.h"
#include "kernel/pool_configurations.h"

using namespace AqualinkAutomate;
using namespace AqualinkAutomate::Kernel;

BOOST_AUTO_TEST_SUITE(DataHub_Circulation_TestSuite)

BOOST_AUTO_TEST_CASE(SetCirculationMode_EmitsOnChange_DualBody)
{
	DataHub hub;
	hub.ApplyPoolConfiguration(PoolConfigurations::DualBody_SharedEquipment, ConfigurationSource::UserSpecified);

	std::vector<std::shared_ptr<DataHub_ConfigEvent_Circulation>> events;
	hub.ConfigUpdateSignal.connect(
		[&events](const std::shared_ptr<DataHub_ConfigEvent>& ev)
		{
			if (ev && ev->Type() == Hub_EventTypes::Circulation)
			{
				events.push_back(std::dynamic_pointer_cast<DataHub_ConfigEvent_Circulation>(ev));
			}
		});

	// Pool -> Spa is a real change: exactly one event, Spa is active.
	hub.SetCirculationMode(CirculationModes::Spa);
	BOOST_REQUIRE_EQUAL(events.size(), 1U);
	BOOST_CHECK(events.front()->Mode() == CirculationModes::Spa);

	auto spa = hub.GetBody(BodyOfWaterIds::Spa);
	auto pool = hub.GetBody(BodyOfWaterIds::Pool);
	BOOST_REQUIRE(spa.has_value());
	BOOST_REQUIRE(pool.has_value());
	BOOST_CHECK(spa->get().IsActive());
	BOOST_CHECK(!pool->get().IsActive());

	const auto payload = events.front()->ToJSON();
	BOOST_CHECK_EQUAL(payload["mode"], "Spa");
	BOOST_CHECK_EQUAL(payload["spa_mode"], true);
	BOOST_CHECK_EQUAL(payload["active_body"], "Spa");
	BOOST_REQUIRE(payload["bodies"].is_array());
	BOOST_CHECK_EQUAL(payload["bodies"].size(), 2U);
}

BOOST_AUTO_TEST_CASE(SetCirculationMode_NoEmitWhenUnchanged)
{
	DataHub hub;
	hub.ApplyPoolConfiguration(PoolConfigurations::DualBody_SharedEquipment, ConfigurationSource::UserSpecified);

	int circulation_events = 0;
	hub.ConfigUpdateSignal.connect(
		[&circulation_events](const std::shared_ptr<DataHub_ConfigEvent>& ev)
		{
			if (ev && ev->Type() == Hub_EventTypes::Circulation)
			{
				++circulation_events;
			}
		});

	// Default mode after ApplyPoolConfiguration is Pool with Pool active. Re-asserting Pool
	// changes nothing and must NOT fan out an event (callers poll this every status frame).
	hub.SetCirculationMode(CirculationModes::Pool);
	BOOST_CHECK_EQUAL(circulation_events, 0);

	// First transition to Spa fires once; a second identical Spa call must be silent.
	hub.SetCirculationMode(CirculationModes::Spa);
	hub.SetCirculationMode(CirculationModes::Spa);
	BOOST_CHECK_EQUAL(circulation_events, 1);
}

BOOST_AUTO_TEST_CASE(HeaterCooldown_NeedsAHeaterThatWasOn_AndIsPublishedOnce)
{
	using namespace AuxillaryTraitsTypes;
	using namespace std::chrono_literals;

	DataHub hub;
	hub.ApplyPoolConfiguration(PoolConfigurations::DualBody_SharedEquipment, ConfigurationSource::UserSpecified);

	auto pump = std::make_shared<AuxillaryDevice>(AuxillaryTypes::Pump, LabelTrait::COMMON_LABEL_FILTER_PUMP);
	pump->AuxillaryTraits.Set(PumpTypeTrait{}, PumpTypes::FilterCirculation);
	pump->AuxillaryTraits.Set(PumpStatusTrait{}, PumpStatuses::Running);
	hub.Devices.Add(pump);
	auto heater = std::make_shared<AuxillaryDevice>(AuxillaryTypes::Heater, "Spa Heat");
	heater->AuxillaryTraits.Set(HeaterStatusTrait{}, HeaterStatuses::Off);
	hub.Devices.Add(heater);

	std::vector<bool> published;
	hub.ConfigUpdateSignal.connect([&published](const std::shared_ptr<DataHub_ConfigEvent>& event)
		{
			if (event && (event->Type() == Hub_EventTypes::Circulation))
			{
				published.push_back(event->ToJSON().at("heater_cooldown").get<bool>());
			}
		});

	const auto now = std::chrono::steady_clock::now();
	BOOST_CHECK(!hub.BeginHeaterCooldown(DataHub::CooldownReason::FilterPumpOff, now));

	// The heater goes off a short time before the pump.
	heater->AuxillaryTraits.Set(HeaterStatusTrait{}, HeaterStatuses::Heating);
	hub.UpdatePanelActivity(now);
	heater->AuxillaryTraits.Set(HeaterStatusTrait{}, HeaterStatuses::Off);
	hub.UpdatePanelActivity(now + 1s);
	BOOST_CHECK(!hub.BeginHeaterCooldown(DataHub::CooldownReason::FilterPumpOff, now + 16min));

	BOOST_CHECK(hub.BeginHeaterCooldown(DataHub::CooldownReason::FilterPumpOff, now + 2s));
	hub.UpdatePanelActivity(now + 2s);
	hub.UpdatePanelActivity(now + 3s);
	// The first event is the pump hold after a heater that stopped: nobody switched anything off yet.
	BOOST_CHECK((published == std::vector<bool>{ false, true }));

	pump->AuxillaryTraits.Set(PumpStatusTrait{}, PumpStatuses::Off);
	hub.UpdatePanelActivity(now + 4s);
	BOOST_CHECK((published == std::vector<bool>{ false, true, false }));

	// A new start of the pump is not a cooldown.
	pump->AuxillaryTraits.Set(PumpStatusTrait{}, PumpStatuses::Running);
	hub.UpdatePanelActivity(now + 5s);
	BOOST_CHECK_EQUAL(published.size(), 3U);

	// It also ends by itself, if the panel keeps the pump on.
	BOOST_CHECK(hub.BeginHeaterCooldown(DataHub::CooldownReason::FilterPumpOff, now + 6s));
	BOOST_CHECK(!hub.HeaterCooldown(now + 16min).has_value());
}

BOOST_AUTO_TEST_CASE(TemperatureCheck_IsPublished_UnlessTheAppStartedThePump)
{
	using namespace AuxillaryTraitsTypes;
	using namespace std::chrono_literals;

	DataHub hub;
	auto pump = std::make_shared<AuxillaryDevice>(AuxillaryTypes::Pump, LabelTrait::COMMON_LABEL_FILTER_PUMP);
	pump->AuxillaryTraits.Set(PumpTypeTrait{}, PumpTypes::FilterCirculation);
	pump->AuxillaryTraits.Set(PumpStatusTrait{}, PumpStatuses::Running);
	hub.Devices.Add(pump);
	auto heater = std::make_shared<AuxillaryDevice>(AuxillaryTypes::Heater, "Solar Heat");
	heater->AuxillaryTraits.Set(HeaterStatusTrait{}, HeaterStatuses::Enabled);
	hub.Devices.Add(heater);

	std::vector<std::string> published;
	hub.ConfigUpdateSignal.connect([&published](const std::shared_ptr<DataHub_ConfigEvent>& event)
		{
			if (event && (event->Type() == Hub_EventTypes::Circulation))
			{
				const auto payload = event->ToJSON();
				BOOST_CHECK_EQUAL(payload.at("heater_cooldown").get<bool>(), false);
				published.push_back(payload.at("panel_activity").get<std::string>());
			}
		});

	auto now = std::chrono::steady_clock::now();
	const auto set_pump = [&](PumpStatuses status)
	{
		pump->AuxillaryTraits.Set(PumpStatusTrait{}, status);
		hub.UpdatePanelActivity(now);
	};

	set_pump(PumpStatuses::Running);
	set_pump(PumpStatuses::Off);
	now += 60min;
	set_pump(PumpStatuses::Running);
	BOOST_CHECK(PanelActivities::TemperatureCheck == hub.PanelActivity(now));
	now += 3min;
	set_pump(PumpStatuses::Off);
	BOOST_CHECK((published == std::vector<std::string>{ "TemperatureCheck", "NoActivity" }));

	now += 60min;
	hub.NoteFilterPumpCommandedOn(now);
	now += 5s;
	set_pump(PumpStatuses::Running);
	BOOST_CHECK(PanelActivities::NoActivity == hub.PanelActivity(now));
	BOOST_CHECK_EQUAL(published.size(), 2U);
}

BOOST_AUTO_TEST_CASE(HeaterThatStops_IsACooldown_UntilThePumpStops)
{
	using namespace AuxillaryTraitsTypes;
	using namespace std::chrono_literals;

	const auto activity_after_heating = [](BodyOfWaterIds body, bool is_disabled, std::chrono::seconds elapsed)
	{
		DataHub hub;
		hub.IsHeaterCooldownDisabled = is_disabled;
		auto pump = std::make_shared<AuxillaryDevice>(AuxillaryTypes::Pump, LabelTrait::COMMON_LABEL_FILTER_PUMP);
		pump->AuxillaryTraits.Set(PumpTypeTrait{}, PumpTypes::FilterCirculation);
		pump->AuxillaryTraits.Set(PumpStatusTrait{}, PumpStatuses::Running);
		hub.Devices.Add(pump);
		auto heater = std::make_shared<AuxillaryDevice>(AuxillaryTypes::Heater, "Heater");
		heater->AuxillaryTraits.Set(BodyOfWaterTrait{}, body);
		heater->AuxillaryTraits.Set(HeaterStatusTrait{}, HeaterStatuses::Heating);
		hub.Devices.Add(heater);

		const auto now = std::chrono::steady_clock::now();
		hub.UpdatePanelActivity(now);
		BOOST_CHECK(PanelActivities::NoActivity == hub.PanelActivity(now));

		// The water has the set temperature.
		heater->AuxillaryTraits.Set(HeaterStatusTrait{}, HeaterStatuses::Enabled);
		hub.UpdatePanelActivity(now + elapsed);
		BOOST_CHECK(!hub.HeaterCooldown(now + elapsed).has_value());
		const auto activity = hub.PanelActivity(now + elapsed);

		// It does not come back with the next start of the pump.
		pump->AuxillaryTraits.Set(PumpStatusTrait{}, PumpStatuses::Off);
		hub.UpdatePanelActivity(now + elapsed + 1s);
		pump->AuxillaryTraits.Set(PumpStatusTrait{}, PumpStatuses::Running);
		hub.UpdatePanelActivity(now + elapsed + 2s);
		BOOST_CHECK(PanelActivities::NoActivity == hub.PanelActivity(now + elapsed + 2s));
		return activity;
	};

	// 25 and 26 December 2026: the pump stopped after 5 min 9 s to 5 min 13 s.
	BOOST_CHECK(PanelActivities::HeaterCooldown == activity_after_heating(BodyOfWaterIds::Pool, false, 5min + 13s));
	BOOST_CHECK(PanelActivities::NoActivity == activity_after_heating(BodyOfWaterIds::Pool, false, 6min));
	BOOST_CHECK(PanelActivities::NoActivity == activity_after_heating(BodyOfWaterIds::Shared, false, 10s));
	BOOST_CHECK(PanelActivities::NoActivity == activity_after_heating(BodyOfWaterIds::Pool, true, 10s));
}

BOOST_AUTO_TEST_CASE(PumpSwitchedOff_WithOnlySolarHeat_IsNotCalledACooldown)
{
	using namespace AuxillaryTraitsTypes;

	const auto activity_for = [](BodyOfWaterIds body)
	{
		DataHub hub;
		auto pump = std::make_shared<AuxillaryDevice>(AuxillaryTypes::Pump, LabelTrait::COMMON_LABEL_FILTER_PUMP);
		pump->AuxillaryTraits.Set(PumpTypeTrait{}, PumpTypes::FilterCirculation);
		pump->AuxillaryTraits.Set(PumpStatusTrait{}, PumpStatuses::Running);
		hub.Devices.Add(pump);
		auto heater = std::make_shared<AuxillaryDevice>(AuxillaryTypes::Heater, "Heater");
		heater->AuxillaryTraits.Set(BodyOfWaterTrait{}, body);
		heater->AuxillaryTraits.Set(HeaterStatusTrait{}, HeaterStatuses::Heating);
		hub.Devices.Add(heater);

		const auto now = std::chrono::steady_clock::now();
		BOOST_CHECK(hub.BeginHeaterCooldown(DataHub::CooldownReason::FilterPumpOff, now));
		return hub.PanelActivity(now);
	};

	BOOST_CHECK(PanelActivities::SolarHeatHold == activity_for(BodyOfWaterIds::Shared));
	BOOST_CHECK(PanelActivities::HeaterCooldown == activity_for(BodyOfWaterIds::Spa));
	BOOST_CHECK(PanelActivities::HeaterCooldown == activity_for(BodyOfWaterIds::Pool));
}

BOOST_AUTO_TEST_SUITE_END()
