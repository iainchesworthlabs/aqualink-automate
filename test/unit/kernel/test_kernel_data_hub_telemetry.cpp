#include <functional>
#include <memory>
#include <vector>

#include <boost/test/unit_test.hpp>
#include <boost/uuid/uuid.hpp>
#include <boost/uuid/uuid_generators.hpp>

#include <nlohmann/json.hpp>

#include "kernel/auxillary_devices/auxillary_device.h"
#include "kernel/auxillary_traits/auxillary_traits_types.h"
#include "kernel/data_hub.h"
#include "kernel/hub_events/data_hub_config_event.h"
#include "kernel/hub_events/data_hub_config_event_chemistry.h"
#include "kernel/hub_events/data_hub_config_event_temperature.h"
#include "kernel/hub_events/hub_eventtypes.h"
#include "kernel/orp.h"
#include "kernel/ph.h"
#include "kernel/temperature.h"
#include "types/units_dimensionless.h"

using namespace AqualinkAutomate;
using namespace AqualinkAutomate::Kernel;

// Regression coverage for the redundant-publish bug: the controller re-reports temperatures and
// chemistry on every status poll, but the DataHub setters must only fan out a ConfigUpdateSignal
// when the underlying value actually changes (mirroring SetCirculationMode). A repeated identical
// reading must be silent so downstream WebSocket/MQTT consumers are not spammed with no-op updates.

namespace
{
	int CountEventsOfType(DataHub& hub, Hub_EventTypes type, const std::function<void()>& actions)
	{
		int count = 0;
		auto connection = hub.ConfigUpdateSignal.connect(
			[&count, type](const std::shared_ptr<DataHub_ConfigEvent>& ev)
			{
				if (ev && ev->Type() == type)
				{
					++count;
				}
			});

		actions();
		connection.disconnect();
		return count;
	}
}

BOOST_AUTO_TEST_SUITE(DataHub_Telemetry_TestSuite)

BOOST_AUTO_TEST_CASE(PoolTemp_EmitsOncePerDistinctValue)
{
	DataHub hub;

	const int events = CountEventsOfType(hub, Hub_EventTypes::Temperature,
		[&hub]()
		{
			// First reading (from the nullopt default) is a change; the two identical re-reports
			// that follow must be silent; the new value fires exactly once more.
			hub.PoolTemp(Temperature::ConvertToTemperatureInCelsius(28.0));
			hub.PoolTemp(Temperature::ConvertToTemperatureInCelsius(28.0));
			hub.PoolTemp(Temperature::ConvertToTemperatureInCelsius(28.0));
			hub.PoolTemp(Temperature::ConvertToTemperatureInCelsius(29.0));
		});

	BOOST_CHECK_EQUAL(events, 2);

	// The latest value is retained even across the suppressed (no-emit) re-reports.
	BOOST_REQUIRE(hub.PoolTemp().has_value());
	BOOST_CHECK_CLOSE(hub.PoolTemp()->InCelsius().value(), 29.0, 0.001);
}

BOOST_AUTO_TEST_CASE(AirTemp_NoReEmitWhenUnchanged)
{
	DataHub hub;

	const int events = CountEventsOfType(hub, Hub_EventTypes::Temperature,
		[&hub]()
		{
			hub.AirTemp(Temperature::ConvertToTemperatureInCelsius(21.5));
			hub.AirTemp(Temperature::ConvertToTemperatureInCelsius(21.5));
		});

	BOOST_CHECK_EQUAL(events, 1);
}

BOOST_AUTO_TEST_CASE(PoolTempSetpoint_NoReEmitWhenUnchanged)
{
	DataHub hub;

	const int events = CountEventsOfType(hub, Hub_EventTypes::Temperature,
		[&hub]()
		{
			hub.PoolTempSetpoint(Temperature::ConvertToTemperatureInCelsius(30.0));
			hub.PoolTempSetpoint(Temperature::ConvertToTemperatureInCelsius(30.0));
			hub.PoolTempSetpoint(Temperature::ConvertToTemperatureInCelsius(31.0));
		});

	BOOST_CHECK_EQUAL(events, 2);
}

BOOST_AUTO_TEST_CASE(SpaTemp_NoReEmitWhenUnchanged)
{
	DataHub hub;

	const int events = CountEventsOfType(hub, Hub_EventTypes::Temperature,
		[&hub]()
		{
			// First reading is a change; the identical re-report is silent; a new
			// value fires exactly once more.
			hub.SpaTemp(Temperature::ConvertToTemperatureInCelsius(37.0));
			hub.SpaTemp(Temperature::ConvertToTemperatureInCelsius(37.0));
			hub.SpaTemp(Temperature::ConvertToTemperatureInCelsius(38.0));
		});

	BOOST_CHECK_EQUAL(events, 2);
	BOOST_REQUIRE(hub.SpaTemp().has_value());
	BOOST_CHECK_CLOSE(hub.SpaTemp()->InCelsius().value(), 38.0, 0.001);
}

BOOST_AUTO_TEST_CASE(PoolTempSetpoint2_EmitsOncePerDistinctValue)
{
	DataHub hub;

	const int events = CountEventsOfType(hub, Hub_EventTypes::Temperature,
		[&hub]()
		{
			// TEMP2 is a second setpoint on the same pool body; the change guard is
			// identical to the other temperature setters.
			hub.PoolTempSetpoint2(Temperature::ConvertToTemperatureInCelsius(29.0));
			hub.PoolTempSetpoint2(Temperature::ConvertToTemperatureInCelsius(29.0));
			hub.PoolTempSetpoint2(Temperature::ConvertToTemperatureInCelsius(30.0));
		});

	BOOST_CHECK_EQUAL(events, 2);
	BOOST_REQUIRE(hub.PoolTempSetpoint2().has_value());
	BOOST_CHECK_CLOSE(hub.PoolTempSetpoint2()->InCelsius().value(), 30.0, 0.001);
}

BOOST_AUTO_TEST_CASE(PoolHeater2Enabled_EmitsOncePerDistinctState)
{
	DataHub hub;

	const int events = CountEventsOfType(hub, Hub_EventTypes::Temperature,
		[&hub]()
		{
			// A bool flag: the first set (from nullopt) is a change, the identical
			// re-set is silent, and flipping the flag fires once more.
			hub.PoolHeater2Enabled(true);
			hub.PoolHeater2Enabled(true);
			hub.PoolHeater2Enabled(false);
		});

	BOOST_CHECK_EQUAL(events, 2);
	BOOST_REQUIRE(hub.PoolHeater2Enabled().has_value());
	BOOST_CHECK_EQUAL(hub.PoolHeater2Enabled().value(), false);
}

BOOST_AUTO_TEST_CASE(ORP_EmitsOncePerDistinctValue)
{
	DataHub hub;

	const int events = CountEventsOfType(hub, Hub_EventTypes::Chemistry,
		[&hub]()
		{
			hub.ORP(ORP(750.0));
			hub.ORP(ORP(750.0));
			hub.ORP(ORP(760.0));
		});

	BOOST_CHECK_EQUAL(events, 2);
}

BOOST_AUTO_TEST_CASE(pH_EmitsOncePerDistinctValue)
{
	DataHub hub;

	const int events = CountEventsOfType(hub, Hub_EventTypes::Chemistry,
		[&hub]()
		{
			hub.pH(pH(7.4f));
			hub.pH(pH(7.4f));
			hub.pH(pH(7.6f));
		});

	BOOST_CHECK_EQUAL(events, 2);
}

BOOST_AUTO_TEST_CASE(SaltLevel_NoReEmitWhenUnchanged)
{
	DataHub hub;

	const int events = CountEventsOfType(hub, Hub_EventTypes::Chemistry,
		[&hub]()
		{
			hub.SaltLevel(3200.0 * Units::ppm);
			hub.SaltLevel(3200.0 * Units::ppm);
			hub.SaltLevel(3300.0 * Units::ppm);
		});

	BOOST_CHECK_EQUAL(events, 2);
}

BOOST_AUTO_TEST_CASE(EmitButtonStateChange_EmitsOncePerDistinctState)
{
	DataHub hub;
	boost::uuids::string_generator gen;
	const auto button = gen("01234567-89ab-cdef-0123-456789abcdef");

	const int events = CountEventsOfType(hub, Hub_EventTypes::ButtonStateChange,
		[&hub, &button]()
		{
			// Re-scraping the same button state every poll must be silent after the first emit.
			hub.EmitButtonStateChange(button, "Running", "Filter Pump");
			hub.EmitButtonStateChange(button, "Running", "Filter Pump");
			hub.EmitButtonStateChange(button, "Running", "Filter Pump");
			// A genuine status change fires once more...
			hub.EmitButtonStateChange(button, "Off", "Filter Pump");
			// ...and a label-only change is also a real change.
			hub.EmitButtonStateChange(button, "Off", "Pool Pump");
		});

	BOOST_CHECK_EQUAL(events, 3);
}

BOOST_AUTO_TEST_CASE(EmitButtonStateChange_TracksButtonsIndependently)
{
	DataHub hub;
	boost::uuids::string_generator gen;
	const auto button_a = gen("01234567-89ab-cdef-0123-456789abcdef");
	const auto button_b = gen("fedcba98-7654-3210-fedc-ba9876543210");

	const int events = CountEventsOfType(hub, Hub_EventTypes::ButtonStateChange,
		[&hub, &button_a, &button_b]()
		{
			// Two different buttons reporting the same status string are distinct states; each
			// fires once. Re-reporting either unchanged is then silent.
			hub.EmitButtonStateChange(button_a, "Running", "Pump A");
			hub.EmitButtonStateChange(button_b, "Running", "Pump B");
			hub.EmitButtonStateChange(button_a, "Running", "Pump A");
			hub.EmitButtonStateChange(button_b, "Running", "Pump B");
		});

	BOOST_CHECK_EQUAL(events, 2);
}

BOOST_AUTO_TEST_SUITE_END()

//=============================================================================
// CurrentTempForReporting: an inactive body reports unavailable (nullopt); the
// active body reports its live temperature. SpaSwitchAssignment lookups miss and
// hit as expected.
//=============================================================================

BOOST_AUTO_TEST_SUITE(DataHub_Reporting_TestSuite)

BOOST_AUTO_TEST_CASE(CurrentTempForReporting_ActiveSpaBody_ReturnsSpaTemp)
{
	DataHub hub;

	// A spa-only single-body system: its lone body (Spa) is marked active, so
	// CurrentTempForReporting(Spa) returns the live spa temperature.
	hub.ApplyPoolConfiguration(PoolConfigurations::SingleBody, ConfigurationSource::Auto, BodyOfWaterIds::Spa);
	hub.SpaTemp(Temperature::ConvertToTemperatureInCelsius(36.5));

	auto reported = hub.CurrentTempForReporting(BodyOfWaterIds::Spa);
	BOOST_REQUIRE(reported.has_value());
	BOOST_CHECK_CLOSE(reported->InCelsius().value(), 36.5, 0.01);
}

BOOST_AUTO_TEST_CASE(CurrentTempForReporting_InactiveBody_ReturnsUnavailable)
{
	DataHub hub;

	// A dual-body system defaults to Pool circulation, so the Spa body is inactive
	// and keeps broadcasting a junk temperature -> reported as unavailable.
	hub.ApplyPoolConfiguration(PoolConfigurations::DualBody_SharedEquipment, ConfigurationSource::Auto);
	hub.SpaTemp(Temperature::ConvertToTemperatureInCelsius(1.0));

	auto reported = hub.CurrentTempForReporting(BodyOfWaterIds::Spa);
	BOOST_CHECK(!reported.has_value());
}

BOOST_AUTO_TEST_CASE(CurrentTempForReporting_NonPoolNonSpaBody_ReturnsUnavailable)
{
	DataHub hub;

	// A fresh hub has no bodies, so GetBody(Shared) is nullopt (the inactive-body guard
	// is skipped) and the switch falls through to its default arm -> unavailable. This
	// covers the neither-Pool-nor-Spa dispatch case.
	auto reported = hub.CurrentTempForReporting(BodyOfWaterIds::Shared);
	BOOST_CHECK(!reported.has_value());

	auto unknown = hub.CurrentTempForReporting(BodyOfWaterIds::Unknown);
	BOOST_CHECK(!unknown.has_value());
}

BOOST_AUTO_TEST_CASE(SpaSwitchAssignment_MissThenHit)
{
	DataHub hub;

	// Unassigned (switch, button) pair -> nullopt.
	BOOST_CHECK(!hub.SpaSwitchAssignment(1, 2).has_value());

	// After assignment the same key resolves to the stored function name.
	hub.SetSpaSwitchAssignment(1, 2, "Spa Jets");
	auto fn = hub.SpaSwitchAssignment(1, 2);
	BOOST_REQUIRE(fn.has_value());
	BOOST_CHECK_EQUAL(fn.value(), "Spa Jets");
}

BOOST_AUTO_TEST_SUITE_END()

//=============================================================================
// DataHub_ConfigEvent_Temperature is the DTO fanned out on a Temperature change.
// The setpoint / heater / spa-setpoint accessors and their ToJSON serialisation
// branches are exercised directly here (the DataHub setters only populate the
// current-temperature fields, never the setpoint fields on the event object).
//=============================================================================

BOOST_AUTO_TEST_SUITE(DataHub_TemperatureEvent_TestSuite)

BOOST_AUTO_TEST_CASE(TemperatureEvent_DefaultsAreEmpty)
{
	DataHub_ConfigEvent_Temperature ev;

	// A freshly constructed event carries no readings; every accessor is nullopt and
	// ToJSON emits an empty object (each has_value() guard takes its false arm).
	BOOST_CHECK(!ev.PoolTemp().has_value());
	BOOST_CHECK(!ev.SpaTemp().has_value());
	BOOST_CHECK(!ev.AirTemp().has_value());
	BOOST_CHECK(!ev.PoolSetpoint().has_value());
	BOOST_CHECK(!ev.PoolSetpoint2().has_value());
	BOOST_CHECK(!ev.PoolHeater2Enabled().has_value());
	BOOST_CHECK(!ev.SpaSetpoint().has_value());

	BOOST_CHECK(ev.ToJSON().empty());
	BOOST_CHECK(ev.Type() == Hub_EventTypes::Temperature);
}

BOOST_AUTO_TEST_CASE(TemperatureEvent_SetpointsAndHeater2RoundTripThroughGettersAndJson)
{
	DataHub_ConfigEvent_Temperature ev;

	ev.PoolSetpoint(Temperature::ConvertToTemperatureInCelsius(30.0));
	ev.PoolSetpoint2(Temperature::ConvertToTemperatureInCelsius(31.0));
	ev.PoolHeater2Enabled(true);
	ev.SpaSetpoint(Temperature::ConvertToTemperatureInCelsius(38.5));

	// Getters return the stored optionals (the setpoint2 / heater2 getter lines).
	BOOST_REQUIRE(ev.PoolSetpoint().has_value());
	BOOST_CHECK_CLOSE(ev.PoolSetpoint()->InCelsius().value(), 30.0, 0.01);
	BOOST_REQUIRE(ev.PoolSetpoint2().has_value());
	BOOST_CHECK_CLOSE(ev.PoolSetpoint2()->InCelsius().value(), 31.0, 0.01);
	BOOST_REQUIRE(ev.PoolHeater2Enabled().has_value());
	BOOST_CHECK_EQUAL(ev.PoolHeater2Enabled().value(), true);
	BOOST_REQUIRE(ev.SpaSetpoint().has_value());
	BOOST_CHECK_CLOSE(ev.SpaSetpoint()->InCelsius().value(), 38.5, 0.01);

	// ToJSON serialises each populated field (the has_value() true arms). Temperatures
	// serialise to a {celsius, fahrenheit} object; the heater flag is a raw bool.
	const auto j = ev.ToJSON();
	BOOST_REQUIRE(j.contains("pool_setpoint"));
	BOOST_CHECK_CLOSE(j["pool_setpoint"]["celsius"].get<double>(), 30.0, 0.01);
	BOOST_REQUIRE(j.contains("pool_setpoint_2"));
	BOOST_CHECK_CLOSE(j["pool_setpoint_2"]["celsius"].get<double>(), 31.0, 0.01);
	BOOST_REQUIRE(j.contains("pool_heater_2_enabled"));
	BOOST_CHECK_EQUAL(j["pool_heater_2_enabled"].get<bool>(), true);
	BOOST_REQUIRE(j.contains("spa_setpoint"));
	BOOST_CHECK_CLOSE(j["spa_setpoint"]["celsius"].get<double>(), 38.5, 0.01);
}

BOOST_AUTO_TEST_CASE(TemperatureEvent_CurrentTemperaturesSerialise)
{
	DataHub_ConfigEvent_Temperature ev;

	ev.PoolTemp(Temperature::ConvertToTemperatureInCelsius(27.0));
	ev.SpaTemp(Temperature::ConvertToTemperatureInCelsius(36.0));
	ev.AirTemp(Temperature::ConvertToTemperatureInCelsius(19.0));

	const auto j = ev.ToJSON();
	BOOST_REQUIRE(j.contains("pool_temp"));
	BOOST_CHECK_CLOSE(j["pool_temp"]["celsius"].get<double>(), 27.0, 0.01);
	BOOST_REQUIRE(j.contains("spa_temp"));
	BOOST_CHECK_CLOSE(j["spa_temp"]["celsius"].get<double>(), 36.0, 0.01);
	BOOST_REQUIRE(j.contains("air_temp"));
	BOOST_CHECK_CLOSE(j["air_temp"]["celsius"].get<double>(), 19.0, 0.01);

	// The setpoint fields were never populated -> their ToJSON guards stay false.
	BOOST_CHECK(!j.contains("pool_setpoint"));
	BOOST_CHECK(!j.contains("spa_setpoint"));
}

//=============================================================================
// Chlorinator state push.
//
// The chlorinator's setpoints / output / health are written straight into per-device traits
// (wire frames, the menu scrape, the command write-through) and none of those announces a
// change, so an open web UI kept showing the previous target until it re-fetched over REST
// ("still 75%, can't set it back to 75"). PublishChlorinatorStateIfChanged is the single,
// change-guarded point that tells WebSocket/MQTT clients.
//=============================================================================

namespace
{
	std::shared_ptr<AuxillaryDevice> AddChlorinator(DataHub& hub)
	{
		using namespace AuxillaryTraitsTypes;

		auto device = std::make_shared<AuxillaryDevice>();
		device->AuxillaryTraits.Set(AuxillaryTypeTrait{}, AuxillaryTypes::Chlorinator);
		device->AuxillaryTraits.Set(LabelTrait{}, std::string{ "AquaPure" });
		hub.Devices.Add(device);
		return device;
	}

	// The chlorinator payload of every chemistry event published while `actions` runs.
	std::vector<nlohmann::json> ChlorinatorPayloadsDuring(DataHub& hub, const std::function<void()>& actions)
	{
		std::vector<nlohmann::json> payloads;
		auto connection = hub.ConfigUpdateSignal.connect(
			[&payloads](const std::shared_ptr<DataHub_ConfigEvent>& ev)
			{
				if (auto chem = std::dynamic_pointer_cast<DataHub_ConfigEvent_Chemistry>(ev))
				{
					if (auto chlorinator = chem->Chlorinator(); chlorinator.has_value())
					{
						payloads.push_back(chlorinator.value());
					}
				}
			});

		actions();
		connection.disconnect();
		return payloads;
	}
}

namespace
{
	std::shared_ptr<AuxillaryDevice> AddPump(DataHub& hub, const std::string& label, bool typed_as_filter)
	{
		using namespace AuxillaryTraitsTypes;

		auto pump = std::make_shared<AuxillaryDevice>();
		pump->AuxillaryTraits.Set(AuxillaryTypeTrait{}, AuxillaryTypes::Pump);
		pump->AuxillaryTraits.Set(LabelTrait{}, label);
		if (typed_as_filter)
		{
			pump->AuxillaryTraits.Set(PumpTypeTrait{}, PumpTypes::FilterCirculation);
		}
		hub.Devices.Add(pump);
		return pump;
	}
}

BOOST_AUTO_TEST_CASE(FilterPump_UntypedFilterPumpDevice_IsInvisibleUntilAdopted)
{
	DataHub hub;
	auto pump = AddPump(hub, "Filter Pump", /*typed_as_filter*/ false);

	// This is the state an equipment-cache restore leaves: present, but not findable as a filter pump.
	BOOST_CHECK(hub.FilterPumps().empty());

	BOOST_CHECK_EQUAL(hub.AdoptUntypedFilterPumps(), static_cast<std::size_t>(1));
	BOOST_REQUIRE_EQUAL(hub.FilterPumps().size(), static_cast<std::size_t>(1));
	BOOST_CHECK(hub.FilterPumps().front().get() == pump.get());

	// Idempotent: nothing left to adopt.
	BOOST_CHECK_EQUAL(hub.AdoptUntypedFilterPumps(), static_cast<std::size_t>(0));
	BOOST_CHECK_EQUAL(hub.FilterPumps().size(), static_cast<std::size_t>(1));
}

BOOST_AUTO_TEST_CASE(FilterPump_Adoption_LeavesOtherPumpsAndNonPumpsAlone)
{
	using namespace AuxillaryTraitsTypes;

	DataHub hub;
	AddPump(hub, "Spa Pump", /*typed_as_filter*/ false);             // a different pump: not ours to classify
	AddPump(hub, "Filter Pump", /*typed_as_filter*/ true);           // already typed: nothing to do

	auto aux = std::make_shared<AuxillaryDevice>();                  // right label, wrong kind of device
	aux->AuxillaryTraits.Set(AuxillaryTypeTrait{}, AuxillaryTypes::Auxillary);
	aux->AuxillaryTraits.Set(LabelTrait{}, std::string{ "Filter Pump" });
	hub.Devices.Add(aux);

	BOOST_CHECK_EQUAL(hub.AdoptUntypedFilterPumps(), static_cast<std::size_t>(0));
	BOOST_CHECK_EQUAL(hub.FilterPumps().size(), static_cast<std::size_t>(1));   // only the already-typed one
	BOOST_CHECK(!aux->AuxillaryTraits.Has(PumpTypeTrait{}));
}

BOOST_AUTO_TEST_CASE(Chlorinator_NoneDiscovered_PublishIsSilent)
{
	DataHub hub;

	const auto payloads = ChlorinatorPayloadsDuring(hub, [&hub]()
		{
			// Absent chlorinator on first observation: clients already render the absence.
			BOOST_CHECK(!hub.PublishChlorinatorStateIfChanged());
			BOOST_CHECK(!hub.PublishChlorinatorStateIfChanged());
		});

	BOOST_CHECK(payloads.empty());
	BOOST_CHECK(hub.ChlorinatorSnapshot().is_null());
}

BOOST_AUTO_TEST_CASE(Chlorinator_PublishesOncePerDistinctState)
{
	using namespace AuxillaryTraitsTypes;

	DataHub hub;
	auto device = AddChlorinator(hub);

	const auto payloads = ChlorinatorPayloadsDuring(hub, [&]()
		{
			device->AuxillaryTraits.Set(ChlorinatorPoolSetpointTrait{}, static_cast<uint8_t>(75));
			BOOST_CHECK(hub.PublishChlorinatorStateIfChanged());      // first sight of the state

			BOOST_CHECK(!hub.PublishChlorinatorStateIfChanged());     // unchanged -> silent
			BOOST_CHECK(!hub.PublishChlorinatorStateIfChanged());

			device->AuxillaryTraits.Set(ChlorinatorPoolSetpointTrait{}, static_cast<uint8_t>(80));
			BOOST_CHECK(hub.PublishChlorinatorStateIfChanged());      // the target moved

			BOOST_CHECK(!hub.PublishChlorinatorStateIfChanged());
		});

	BOOST_REQUIRE_EQUAL(payloads.size(), static_cast<std::size_t>(2));
	BOOST_CHECK_EQUAL(payloads[0]["pool_setpoint_percent"].get<int>(), 75);
	BOOST_CHECK_EQUAL(payloads[1]["pool_setpoint_percent"].get<int>(), 80);

	// The pushed object is the SAME one the REST payload carries.
	BOOST_CHECK(payloads.back() == hub.ChlorinatorSnapshot());
}

BOOST_AUTO_TEST_CASE(Chlorinator_SpaSetpointChange_IsPublishedToo)
{
	using namespace AuxillaryTraitsTypes;

	DataHub hub;
	auto device = AddChlorinator(hub);

	const auto payloads = ChlorinatorPayloadsDuring(hub, [&]()
		{
			device->AuxillaryTraits.Set(ChlorinatorPoolSetpointTrait{}, static_cast<uint8_t>(65));
			hub.PublishChlorinatorStateIfChanged();

			// A change made at the panel / in iAqualink arrives via the scrape as a trait write.
			device->AuxillaryTraits.Set(ChlorinatorSpaSetpointTrait{}, static_cast<uint8_t>(80));
			BOOST_CHECK(hub.PublishChlorinatorStateIfChanged());
		});

	BOOST_REQUIRE_EQUAL(payloads.size(), static_cast<std::size_t>(2));
	BOOST_CHECK_EQUAL(payloads[1]["pool_setpoint_percent"].get<int>(), 65);
	BOOST_CHECK_EQUAL(payloads[1]["spa_setpoint_percent"].get<int>(), 80);
}

BOOST_AUTO_TEST_CASE(ChemistryEvent_CarriesChlorinatorOnlyWhenSet)
{
	DataHub_ConfigEvent_Chemistry salt_only;
	salt_only.SaltLevel(3200.0 * Units::ppm);
	BOOST_CHECK(!salt_only.ToJSON().contains("chlorinator"));

	DataHub_ConfigEvent_Chemistry with_chlorinator;
	with_chlorinator.Chlorinator(nlohmann::json{ { "setpoint_percent", 65 } });
	const auto j = with_chlorinator.ToJSON();
	BOOST_REQUIRE(j.contains("chlorinator"));
	BOOST_CHECK_EQUAL(j["chlorinator"]["setpoint_percent"].get<int>(), 65);

	// A chlorinator that has gone away is reported as an explicit null, not omitted.
	DataHub_ConfigEvent_Chemistry gone;
	gone.Chlorinator(nlohmann::json{});
	const auto gone_json = gone.ToJSON();
	BOOST_REQUIRE(gone_json.contains("chlorinator"));
	BOOST_CHECK(gone_json["chlorinator"].is_null());
}

BOOST_AUTO_TEST_CASE(ChlorinatorConfiguredSetpoint_HasNoPassiveFallback)
{
	using namespace AuxillaryTraitsTypes;

	DataHub hub;
	auto device = AddChlorinator(hub);

	// Only the passive last-generating % is known (derived from the live 0x11 frame).
	device->AuxillaryTraits.Set(ChlorinatorLastGeneratingTrait{}, static_cast<uint8_t>(60));

	// The display value falls back to it, but the CONFIGURED value must not: comparing the wire
	// against a value derived from the wire would always "agree".
	BOOST_CHECK(!hub.ChlorinatorConfiguredSetpoint(*device).has_value());
	BOOST_REQUIRE(hub.ChlorinatorResolvedSetpoint(*device).has_value());
	BOOST_CHECK_EQUAL(hub.ChlorinatorResolvedSetpoint(*device).value(), static_cast<uint8_t>(60));

	// Once a configured value exists it wins for both.
	device->AuxillaryTraits.Set(ChlorinatorPoolSetpointTrait{}, static_cast<uint8_t>(75));
	BOOST_REQUIRE(hub.ChlorinatorConfiguredSetpoint(*device).has_value());
	BOOST_CHECK_EQUAL(hub.ChlorinatorConfiguredSetpoint(*device).value(), static_cast<uint8_t>(75));
	BOOST_CHECK_EQUAL(hub.ChlorinatorResolvedSetpoint(*device).value(), static_cast<uint8_t>(75));
}

BOOST_AUTO_TEST_CASE(ChlorinatorSetpointRefreshRequest_IsOneShot)
{
	DataHub hub;

	BOOST_CHECK(!hub.ConsumeChlorinatorSetpointRefreshRequest());

	hub.RequestChlorinatorSetpointRefresh();
	hub.RequestChlorinatorSetpointRefresh();   // idempotent: still one request
	BOOST_CHECK(hub.ConsumeChlorinatorSetpointRefreshRequest());
	BOOST_CHECK(!hub.ConsumeChlorinatorSetpointRefreshRequest());
}

BOOST_AUTO_TEST_CASE(ChlorinatorSetpointCommandWindow)
{
	using namespace std::chrono_literals;

	DataHub hub;
	BOOST_CHECK(!hub.ChlorinatorSetpointCommandWithin(60s));   // never commanded

	hub.NoteChlorinatorSetpointCommand();
	BOOST_CHECK(hub.ChlorinatorSetpointCommandWithin(60s));
	BOOST_CHECK(!hub.ChlorinatorSetpointCommandWithin(0s));    // zero-length window
}

// Seen on a REV T panel: 60, 55 (command), 60 (the page opens), 55, for up to 30 s.
BOOST_AUTO_TEST_CASE(Chlorinator_AnOldReportAfterACommand_IsNotShown)
{
	using namespace AuxillaryTraitsTypes;
	using namespace std::chrono_literals;

	DataHub hub;
	auto device = AddChlorinator(hub);
	const auto shown = [&device] { return static_cast<int>(device->AuxillaryTraits.TryGet(ChlorinatorPoolSetpointTrait{}).value()); };
	const auto start = std::chrono::steady_clock::now();
	const auto since = std::chrono::system_clock::now();

	device->AuxillaryTraits.Set(ChlorinatorPoolSetpointTrait{}, static_cast<uint8_t>(55));   // the target of the command
	hub.ExpectChlorinatorSetpoint(BodyOfWaterIds::Pool, 55, start);
	hub.ShowReportedChlorinatorSetpoint(BodyOfWaterIds::Pool, 60, start + 5s);
	BOOST_CHECK_EQUAL(shown(), 55);
	BOOST_CHECK(hub.ChlorinatorSetpointReportedSince(BodyOfWaterIds::Pool, 60, since));       // still evidence

	hub.ShowReportedChlorinatorSetpoint(BodyOfWaterIds::Pool, 55, start + 7s);
	hub.ShowReportedChlorinatorSetpoint(BodyOfWaterIds::Pool, 60, start + 9s);                // the menu of the OneTouch
	BOOST_CHECK_EQUAL(shown(), 55);

	// The other body has no command.
	hub.ShowReportedChlorinatorSetpoint(BodyOfWaterIds::Spa, 40, start + 9s);
	BOOST_CHECK(device->AuxillaryTraits.TryGet(ChlorinatorSpaSetpointTrait{}) == 40);

	// The last report was the old value, so the app reads it again after the wait, one time only.
	BOOST_CHECK(!hub.ConsumeChlorinatorSetpointRefreshRequest(start + 29s));
	BOOST_CHECK(hub.ConsumeChlorinatorSetpointRefreshRequest(start + 30s));
	BOOST_CHECK(!hub.ConsumeChlorinatorSetpointRefreshRequest(start + 31s));
	hub.ShowReportedChlorinatorSetpoint(BodyOfWaterIds::Pool, 60, start + 40s);
	BOOST_CHECK_EQUAL(shown(), 60);
}

BOOST_AUTO_TEST_CASE(Chlorinator_AReportNearTheTarget_AndAFailedCommand)
{
	using namespace AuxillaryTraitsTypes;
	using namespace std::chrono_literals;

	DataHub hub;
	auto device = AddChlorinator(hub);
	const auto shown = [&device] { return static_cast<int>(device->AuxillaryTraits.TryGet(ChlorinatorPoolSetpointTrait{}).value()); };
	const auto start = std::chrono::steady_clock::now();

	// The panel rounds to a step of 5%.
	hub.ExpectChlorinatorSetpoint(BodyOfWaterIds::Pool, 93, start);
	hub.ShowReportedChlorinatorSetpoint(BodyOfWaterIds::Pool, 95, start + 5s);
	BOOST_CHECK_EQUAL(shown(), 95);
	BOOST_CHECK(!hub.ConsumeChlorinatorSetpointRefreshRequest(start + 30s));

	// After a failure, the panel is right at once. The failure of an older command changes nothing.
	hub.ExpectChlorinatorSetpoint(BodyOfWaterIds::Pool, 55, start + 40s);
	hub.ForgetExpectedChlorinatorSetpoint(BodyOfWaterIds::Pool, 93);
	hub.ShowReportedChlorinatorSetpoint(BodyOfWaterIds::Pool, 80, start + 41s);
	BOOST_CHECK_EQUAL(shown(), 95);
	hub.ForgetExpectedChlorinatorSetpoint(BodyOfWaterIds::Pool, 55);
	hub.ShowReportedChlorinatorSetpoint(BodyOfWaterIds::Pool, 80, start + 42s);
	BOOST_CHECK_EQUAL(shown(), 80);
}

BOOST_AUTO_TEST_CASE(Chlorinator_RestoredSetpoints_AreFlaggedCachedUntilConfirmed)
{
	using namespace AuxillaryTraitsTypes;

	DataHub hub;
	auto device = AddChlorinator(hub);
	device->AuxillaryTraits.Set(ChlorinatorPoolSetpointTrait{}, static_cast<uint8_t>(65));
	device->AuxillaryTraits.Set(ChlorinatorSpaSetpointTrait{}, static_cast<uint8_t>(80));

	// Nothing restored from the cache: both are live values.
	BOOST_CHECK(!hub.ChlorinatorSetpointsCached());
	BOOST_CHECK(!hub.ChlorinatorSnapshot()["setpoints_cached"].get<bool>());

	hub.MarkChlorinatorSetpointCached(BodyOfWaterIds::Pool);
	hub.MarkChlorinatorSetpointCached(BodyOfWaterIds::Spa);
	BOOST_CHECK(hub.ChlorinatorSetpointsCached());
	BOOST_CHECK(hub.ChlorinatorSnapshot()["setpoints_cached"].get<bool>());

	// Confirming one body leaves the other flagged: the note must stay while ANY shown target is
	// still unconfirmed.
	hub.ConfirmChlorinatorSetpoint(BodyOfWaterIds::Pool);
	BOOST_CHECK(hub.ChlorinatorSnapshot()["setpoints_cached"].get<bool>());

	hub.ConfirmChlorinatorSetpoint(BodyOfWaterIds::Spa);
	BOOST_CHECK(!hub.ChlorinatorSetpointsCached());
	BOOST_CHECK(!hub.ChlorinatorSnapshot()["setpoints_cached"].get<bool>());
}

BOOST_AUTO_TEST_CASE(Chlorinator_CachedFlagWithoutAValue_IsNotReported)
{
	using namespace AuxillaryTraitsTypes;

	DataHub hub;
	auto device = AddChlorinator(hub);
	device->AuxillaryTraits.Set(ChlorinatorPoolSetpointTrait{}, static_cast<uint8_t>(65));

	// The spa target was never learned, so a stray spa flag must not light the "cached" note.
	hub.MarkChlorinatorSetpointCached(BodyOfWaterIds::Spa);
	BOOST_CHECK(!hub.ChlorinatorSnapshot()["setpoints_cached"].get<bool>());
}

BOOST_AUTO_TEST_CASE(Chlorinator_ConfirmingACachedSetpoint_IsPublishedEvenIfTheValueIsUnchanged)
{
	using namespace AuxillaryTraitsTypes;

	DataHub hub;
	auto device = AddChlorinator(hub);
	device->AuxillaryTraits.Set(ChlorinatorPoolSetpointTrait{}, static_cast<uint8_t>(65));
	hub.MarkChlorinatorSetpointCached(BodyOfWaterIds::Pool);

	const auto payloads = ChlorinatorPayloadsDuring(hub, [&]()
		{
			BOOST_CHECK(hub.PublishChlorinatorStateIfChanged());     // first sight: cached

			// The scrape reads the SAME 65%: the trait does not change, but the target is now live.
			device->AuxillaryTraits.Set(ChlorinatorPoolSetpointTrait{}, static_cast<uint8_t>(65));
			hub.ConfirmChlorinatorSetpoint(BodyOfWaterIds::Pool);
			BOOST_CHECK(hub.PublishChlorinatorStateIfChanged());
		});

	BOOST_REQUIRE_EQUAL(payloads.size(), static_cast<std::size_t>(2));
	BOOST_CHECK(payloads[0]["setpoints_cached"].get<bool>());
	BOOST_CHECK(!payloads[1]["setpoints_cached"].get<bool>());
}

BOOST_AUTO_TEST_SUITE_END()
