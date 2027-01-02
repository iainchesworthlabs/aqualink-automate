#include <algorithm>
#include <chrono>
#include <cstdint>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <vector>

#include <boost/test/unit_test.hpp>

#include <boost/asio/io_context.hpp>

#include "alerting/alert_condition.h"
#include "alerting/alert_monitor.h"
#include "devices/capabilities/comms_reporting.h"
#include "devices/capabilities/heater_reporting.h"
#include "interfaces/idevice.h"
#include "interfaces/ideviceidentifier.h"
#include "kernel/auxillary_devices/auxillary_device.h"
#include "kernel/auxillary_devices/chlorinator_status.h"
#include "kernel/auxillary_devices/heater_report.h"
#include "kernel/auxillary_traits/auxillary_traits_types.h"
#include "kernel/data_hub.h"
#include "kernel/equipment_hub.h"
#include "kernel/preferences_hub.h"
#include "kernel/statistics_hub.h"
#include "options/options_alerting_options.h"
#include "types/units_dimensionless.h"
#include "jandy/messages/jandy_message_ids.h"

#include "support/unit_test_hublocatorinjector.h"

using namespace AqualinkAutomate;
using namespace AqualinkAutomate::Alerting;

namespace
{
	// Records every transition the monitor emits so a test can assert the edge
	// sequence (and prove latching suppresses repeats).
	struct SinkRecorder
	{
		std::vector<AlertTransition> transitions;

		AlertMonitor::Sink AsSink()
		{
			return [this](const AlertTransition& t) { transitions.push_back(t); };
		}

		std::size_t CountFor(std::string_view key) const
		{
			std::size_t n = 0;
			for (const auto& t : transitions) { if (t.condition == key) { ++n; } }
			return n;
		}
	};

	// The evaluators read ChlorinatorHealthFlagsTrait (the wire status byte is a true
	// bitfield, so more than one flag can be active at once); ChlorinatorHealthTrait
	// remains the single worst-of-the-set value. Tests that only care about a single
	// flag being active set both traits to the same one-element state via this helper,
	// so the two can never (accidentally) disagree.
	void SetHealth(const std::shared_ptr<Kernel::AuxillaryDevice>& chlor, Kernel::ChlorinatorHealth health)
	{
		using namespace Kernel::AuxillaryTraitsTypes;
		chlor->AuxillaryTraits.Set(ChlorinatorHealthTrait{}, health);
		chlor->AuxillaryTraits.Set(ChlorinatorHealthFlagsTrait{}, std::set<Kernel::ChlorinatorHealth>{ health });
	}

	std::shared_ptr<Kernel::AuxillaryDevice> MakeChlorinator(Kernel::ChlorinatorHealth health)
	{
		using namespace Kernel::AuxillaryTraitsTypes;
		auto chlor = std::make_shared<Kernel::AuxillaryDevice>();
		chlor->AuxillaryTraits.Set(AuxillaryTypeTrait{}, AuxillaryTypes::Chlorinator);
		chlor->AuxillaryTraits.Set(LabelTrait{}, std::string{ "AquaPure" });
		chlor->AuxillaryTraits.Set(ChlorinatorStatusTrait{}, Kernel::ChlorinatorStatuses::On);
		SetHealth(chlor, health);
		return chlor;
	}
}

BOOST_FIXTURE_TEST_SUITE(TestSuite_AlertMonitor, Test::HubLocatorInjector)

// salt_low raises below the threshold and only clears after +100 ppm hysteresis,
// so a reading hovering at the boundary cannot flap.
BOOST_AUTO_TEST_CASE(SaltLow_RaisesBelowThreshold_ClearsWithHysteresis)
{
	boost::asio::io_context io;
	Options::Alerting::AlertingSettings settings;
	settings.salt_low_ppm = 2600;

	AlertMonitor monitor(io, *this, settings);
	SinkRecorder rec;
	monitor.AddSink(rec.AsSink());

	// AlertMonitor reads the threshold live from PreferencesHub (seeded from the
	// CLI in production); set it explicitly in the test.
	Find<Kernel::PreferencesHub>()->AlertSaltLowPpm = 2600;

	auto data_hub = Find<Kernel::DataHub>();

	// Below threshold -> raise, carrying the structured values behind the
	// detail prose (the UI's translated alert text and webhook automations
	// consume these instead of parsing English).
	data_hub->SaltLevel(2000 * Units::ppm);
	monitor.EvaluateSaltLow();
	BOOST_REQUIRE_EQUAL(rec.CountFor(ConditionKeys::SaltLow), 1u);
	BOOST_CHECK(rec.transitions.back().raised);
	BOOST_CHECK(monitor.IsRaised(ConditionKeys::SaltLow));
	BOOST_CHECK_EQUAL(2000.0, rec.transitions.back().params.at("salt_ppm").get<double>());
	BOOST_CHECK_EQUAL(2600.0, rec.transitions.back().params.at("threshold_ppm").get<double>());

	// Inside the hysteresis band (>= threshold but < threshold+100) -> stay raised.
	data_hub->SaltLevel(2650 * Units::ppm);
	monitor.EvaluateSaltLow();
	BOOST_CHECK_EQUAL(rec.CountFor(ConditionKeys::SaltLow), 1u); // no new transition
	BOOST_CHECK(monitor.IsRaised(ConditionKeys::SaltLow));

	// Above threshold + 100 -> clear.
	data_hub->SaltLevel(2750 * Units::ppm);
	monitor.EvaluateSaltLow();
	BOOST_REQUIRE_EQUAL(rec.CountFor(ConditionKeys::SaltLow), 2u);
	BOOST_CHECK(!rec.transitions.back().raised);
	BOOST_CHECK(!monitor.IsRaised(ConditionKeys::SaltLow));
}

// salt_low_ppm == 0 disables the salt check entirely.
BOOST_AUTO_TEST_CASE(SaltLow_Disabled_NeverRaises)
{
	boost::asio::io_context io;
	Options::Alerting::AlertingSettings settings;
	settings.salt_low_ppm = 0;

	AlertMonitor monitor(io, *this, settings);
	SinkRecorder rec;
	monitor.AddSink(rec.AsSink());

	Find<Kernel::PreferencesHub>()->AlertSaltLowPpm = 0;   // disables the check
	Find<Kernel::DataHub>()->SaltLevel(500 * Units::ppm);
	monitor.EvaluateSaltLow();
	BOOST_CHECK_EQUAL(rec.CountFor(ConditionKeys::SaltLow), 0u);
}

// chlorinator_fault latches on a hard fault and clears on recovery.
BOOST_AUTO_TEST_CASE(ChlorinatorFault_RaisesOnGeneralFault_ClearsOnOk)
{
	boost::asio::io_context io;
	Options::Alerting::AlertingSettings settings;

	AlertMonitor monitor(io, *this, settings);
	SinkRecorder rec;
	monitor.AddSink(rec.AsSink());

	auto data_hub = Find<Kernel::DataHub>();
	auto chlor = MakeChlorinator(Kernel::ChlorinatorHealth::Ok);
	data_hub->Devices.Add(chlor);

	monitor.EvaluateChlorinatorFault();
	BOOST_CHECK(!monitor.IsRaised(ConditionKeys::ChlorinatorFault));

	SetHealth(chlor, Kernel::ChlorinatorHealth::GeneralFault);
	monitor.EvaluateChlorinatorFault();
	BOOST_CHECK(monitor.IsRaised(ConditionKeys::ChlorinatorFault));
	BOOST_CHECK_EQUAL(rec.CountFor(ConditionKeys::ChlorinatorFault), 1u);

	SetHealth(chlor, Kernel::ChlorinatorHealth::Ok);
	monitor.EvaluateChlorinatorFault();
	BOOST_CHECK(!monitor.IsRaised(ConditionKeys::ChlorinatorFault));
	BOOST_CHECK_EQUAL(rec.CountFor(ConditionKeys::ChlorinatorFault), 2u);
}

// chlorinator_warning raises on ANY cell warning (not just low salt), names the
// specific warning in the detail, and clears on recovery — without tripping the
// hard-fault condition.
BOOST_AUTO_TEST_CASE(ChlorinatorWarning_RaisesOnWarning_NamesIt_ClearsOnOk)
{
	boost::asio::io_context io;
	Options::Alerting::AlertingSettings settings;

	AlertMonitor monitor(io, *this, settings);
	SinkRecorder rec;
	monitor.AddSink(rec.AsSink());

	auto data_hub = Find<Kernel::DataHub>();
	auto chlor = MakeChlorinator(Kernel::ChlorinatorHealth::Ok);
	data_hub->Devices.Add(chlor);

	monitor.EvaluateChlorinatorWarning();
	BOOST_CHECK(!monitor.IsRaised(ConditionKeys::ChlorinatorWarning));

	// A No-Flow warning (NOT low salt) must still be surfaced and named.
	SetHealth(chlor, Kernel::ChlorinatorHealth::Warning_NoFlow);
	monitor.EvaluateChlorinatorWarning();
	monitor.EvaluateChlorinatorFault();
	BOOST_CHECK(monitor.IsRaised(ConditionKeys::ChlorinatorWarning));
	BOOST_CHECK(!monitor.IsRaised(ConditionKeys::ChlorinatorFault));   // a warning is not a fault
	BOOST_REQUIRE_EQUAL(rec.CountFor(ConditionKeys::ChlorinatorWarning), 1u);
	BOOST_CHECK(rec.transitions.back().detail.find("No flow") != std::string::npos);
	// The params carry the raw health enum name so the UI maps it to its own
	// translated label (swg_health.* catalog keys) instead of parsing the prose.
	BOOST_CHECK_EQUAL("Warning_NoFlow", rec.transitions.back().params.at("health").get<std::string>());

	// Recovery clears it.
	SetHealth(chlor, Kernel::ChlorinatorHealth::Ok);
	monitor.EvaluateChlorinatorWarning();
	BOOST_CHECK(!monitor.IsRaised(ConditionKeys::ChlorinatorWarning));
	BOOST_CHECK_EQUAL(rec.CountFor(ConditionKeys::ChlorinatorWarning), 2u);
}

// A hard fault raises chlorinator_fault but NOT chlorinator_warning, so the two
// severities stay distinct; the fault detail names the specific fault.
BOOST_AUTO_TEST_CASE(ChlorinatorWarning_NotRaisedByHardFault)
{
	boost::asio::io_context io;
	Options::Alerting::AlertingSettings settings;

	AlertMonitor monitor(io, *this, settings);
	SinkRecorder rec;
	monitor.AddSink(rec.AsSink());

	auto data_hub = Find<Kernel::DataHub>();
	auto chlor = MakeChlorinator(Kernel::ChlorinatorHealth::Error_CheckPCB);
	data_hub->Devices.Add(chlor);

	monitor.EvaluateChlorinatorWarning();
	monitor.EvaluateChlorinatorFault();

	BOOST_CHECK(!monitor.IsRaised(ConditionKeys::ChlorinatorWarning));
	BOOST_CHECK(monitor.IsRaised(ConditionKeys::ChlorinatorFault));
	BOOST_CHECK(rec.transitions.back().detail.find("Check PCB") != std::string::npos);
}

// Every catalogued cell WARNING (not just No-Flow / low salt) is surfaced and
// named in the detail — this exercises the full ChlorinatorWarningLabel map.
BOOST_AUTO_TEST_CASE(ChlorinatorWarning_NamesEveryCatalogWarning)
{
	struct Case { Kernel::ChlorinatorHealth health; const char* text; };
	const Case cases[] = {
		{ Kernel::ChlorinatorHealth::Warning_LowSalt,        "Low salt" },
		{ Kernel::ChlorinatorHealth::Warning_HighSalt,       "High salt" },
		{ Kernel::ChlorinatorHealth::Warning_HighCurrent,    "High current" },
		{ Kernel::ChlorinatorHealth::Warning_CleanCell,      "Clean cell" },
		{ Kernel::ChlorinatorHealth::Warning_LowVoltage,     "Low voltage" },
		{ Kernel::ChlorinatorHealth::Warning_LowTemperature, "Low temperature" },
	};

	for (const auto& c : cases)
	{
		boost::asio::io_context io;
		Options::Alerting::AlertingSettings settings;

		AlertMonitor monitor(io, *this, settings);
		SinkRecorder rec;
		monitor.AddSink(rec.AsSink());

		auto data_hub = Find<Kernel::DataHub>();
		auto chlor = MakeChlorinator(c.health);
		data_hub->Devices.Add(chlor);

		monitor.EvaluateChlorinatorWarning();
		BOOST_CHECK(monitor.IsRaised(ConditionKeys::ChlorinatorWarning));
		BOOST_REQUIRE_EQUAL(rec.CountFor(ConditionKeys::ChlorinatorWarning), 1u);
		BOOST_CHECK_MESSAGE(rec.transitions.back().detail.find(c.text) != std::string::npos,
			std::string{ "warning detail should name: " } + c.text);

		// The DataHub is shared across this fixture instance: drop the device so the
		// next case evaluates ITS chlorinator alone rather than the first-added one.
		data_hub->Devices.Remove(chlor);
	}
}

// The wire status byte is a true bitfield, so a hard fault and a warning can be
// active simultaneously (e.g. a check-PCB fault reported alongside a low-salt
// warning). Both conditions must raise at once - previously impossible, since both
// evaluators read the same single ChlorinatorHealthTrait value and could therefore
// only ever match one predicate per poll.
BOOST_AUTO_TEST_CASE(ChlorinatorWarningAndFault_BothRaiseSimultaneously)
{
	boost::asio::io_context io;
	Options::Alerting::AlertingSettings settings;

	AlertMonitor monitor(io, *this, settings);
	SinkRecorder rec;
	monitor.AddSink(rec.AsSink());

	auto data_hub = Find<Kernel::DataHub>();
	auto chlor = MakeChlorinator(Kernel::ChlorinatorHealth::Ok);
	data_hub->Devices.Add(chlor);

	// Wire byte 0x82 = Warning_LowSalt | Error_CheckPCB.
	using namespace Kernel::AuxillaryTraitsTypes;
	chlor->AuxillaryTraits.Set(ChlorinatorHealthTrait{}, Kernel::ChlorinatorHealth::Error_CheckPCB);
	chlor->AuxillaryTraits.Set(ChlorinatorHealthFlagsTrait{}, std::set<Kernel::ChlorinatorHealth>{
		Kernel::ChlorinatorHealth::Warning_LowSalt, Kernel::ChlorinatorHealth::Error_CheckPCB });

	monitor.EvaluateChlorinatorWarning();
	monitor.EvaluateChlorinatorFault();

	BOOST_CHECK(monitor.IsRaised(ConditionKeys::ChlorinatorWarning));
	BOOST_CHECK(monitor.IsRaised(ConditionKeys::ChlorinatorFault));

	BOOST_REQUIRE_EQUAL(rec.CountFor(ConditionKeys::ChlorinatorWarning), 1u);
	BOOST_CHECK(rec.transitions.back().detail.find("Check PCB") != std::string::npos);

	// Each condition's params.health names the flag relevant to THAT condition (not
	// the other one), so a warning's params never point at an unrelated fault name.
	auto warning_transition = std::find_if(rec.transitions.begin(), rec.transitions.end(),
		[](const AlertTransition& t) { return t.condition == ConditionKeys::ChlorinatorWarning; });
	BOOST_REQUIRE(warning_transition != rec.transitions.end());
	BOOST_CHECK_EQUAL("Warning_LowSalt", warning_transition->params.at("health").get<std::string>());

	auto fault_transition = std::find_if(rec.transitions.begin(), rec.transitions.end(),
		[](const AlertTransition& t) { return t.condition == ConditionKeys::ChlorinatorFault; });
	BOOST_REQUIRE(fault_transition != rec.transitions.end());
	BOOST_CHECK_EQUAL("Error_CheckPCB", fault_transition->params.at("health").get<std::string>());
}

// Start() is idempotent: a second call while already running is a no-op (does not
// re-subscribe or re-baseline).
BOOST_AUTO_TEST_CASE(Start_IsIdempotent)
{
	boost::asio::io_context io;
	Options::Alerting::AlertingSettings settings;

	AlertMonitor monitor(io, *this, settings);

	std::int64_t now = 2000;
	monitor.SetClock([&now] { return now; });

	monitor.Start();
	BOOST_CHECK_NO_THROW(monitor.Start());   // second Start takes the already-running early return
	monitor.Stop();

	// Stop() is likewise a no-op once already stopped.
	BOOST_CHECK_NO_THROW(monitor.Stop());
}

// salt_low never raises on absent data: a salt reading of exactly 0 means "no
// sample yet", so the check returns before evaluating the threshold.
BOOST_AUTO_TEST_CASE(SaltLow_ZeroReading_NeverRaises)
{
	boost::asio::io_context io;
	Options::Alerting::AlertingSettings settings;
	settings.salt_low_ppm = 2600;

	AlertMonitor monitor(io, *this, settings);
	SinkRecorder rec;
	monitor.AddSink(rec.AsSink());

	Find<Kernel::PreferencesHub>()->AlertSaltLowPpm = 2600;

	// No salt sample yet (0 ppm) -> absent-data guard fires; no alert despite the
	// threshold being 2600.
	Find<Kernel::DataHub>()->SaltLevel(0.0 * Units::ppm);
	monitor.EvaluateSaltLow();
	BOOST_CHECK(!monitor.IsRaised(ConditionKeys::SaltLow));
	BOOST_CHECK_EQUAL(rec.CountFor(ConditionKeys::SaltLow), 0u);
}

// service_mode tracks the DataHub equipment mode.
BOOST_AUTO_TEST_CASE(ServiceMode_TracksEquipmentMode)
{
	boost::asio::io_context io;
	Options::Alerting::AlertingSettings settings;

	AlertMonitor monitor(io, *this, settings);
	SinkRecorder rec;
	monitor.AddSink(rec.AsSink());

	auto data_hub = Find<Kernel::DataHub>();

	data_hub->Mode(Kernel::EquipmentMode::Service);
	monitor.EvaluateServiceMode();
	BOOST_CHECK(monitor.IsRaised(ConditionKeys::ServiceMode));

	data_hub->Mode(Kernel::EquipmentMode::Normal);
	monitor.EvaluateServiceMode();
	BOOST_CHECK(!monitor.IsRaised(ConditionKeys::ServiceMode));

	BOOST_CHECK_EQUAL(rec.CountFor(ConditionKeys::ServiceMode), 2u);
}

// Timeout mode has its own alert, and the change of the mode is sufficient to raise it.
BOOST_AUTO_TEST_CASE(TimeoutMode_FollowsTheModeWithoutAnotherEvent)
{
	boost::asio::io_context io;
	Options::Alerting::AlertingSettings settings;

	AlertMonitor monitor(io, *this, settings);
	SinkRecorder rec;
	monitor.AddSink(rec.AsSink());
	monitor.Start();

	auto data_hub = Find<Kernel::DataHub>();

	data_hub->Mode(Kernel::EquipmentMode::Service);
	BOOST_CHECK(monitor.IsRaised(ConditionKeys::ServiceMode));
	BOOST_CHECK(!monitor.IsRaised(ConditionKeys::TimeoutMode));

	data_hub->Mode(Kernel::EquipmentMode::TimeOut);
	BOOST_CHECK(!monitor.IsRaised(ConditionKeys::ServiceMode));
	BOOST_CHECK(monitor.IsRaised(ConditionKeys::TimeoutMode));

	data_hub->Mode(Kernel::EquipmentMode::Normal);
	BOOST_CHECK(!monitor.IsRaised(ConditionKeys::TimeoutMode));

	BOOST_CHECK_EQUAL(rec.CountFor(ConditionKeys::ServiceMode), 2u);
	BOOST_CHECK_EQUAL(rec.CountFor(ConditionKeys::TimeoutMode), 2u);

	monitor.Stop();
}

// The panel counts as connected from the first decoded message until serial_comms_loss
// raises, and again once traffic resumes.
BOOST_AUTO_TEST_CASE(PanelConnected_FollowsTraffic)
{
	boost::asio::io_context io;
	Options::Alerting::AlertingSettings settings;
	AlertMonitor monitor(io, *this, settings);
	Find<Kernel::PreferencesHub>()->AlertCommsTimeoutSeconds = 60;

	std::int64_t now = 1000;
	monitor.SetClock([&now] { return now; });
	auto stats = Find<Kernel::StatisticsHub>();

	monitor.Start();
	BOOST_CHECK(!monitor.IsPanelConnected());

	stats->MessageCounts[Messages::JandyMessageIds::AQUARITE_Percent] += 1u;
	BOOST_CHECK(monitor.IsPanelConnected());
	monitor.EvaluateSerialCommsLoss();

	now += 60;
	monitor.EvaluateSerialCommsLoss();
	BOOST_CHECK(!monitor.IsPanelConnected());

	stats->MessageCounts[Messages::JandyMessageIds::AQUARITE_Percent] += 1u;
	monitor.EvaluateSerialCommsLoss();
	BOOST_CHECK(monitor.IsPanelConnected());

	monitor.Stop();
}

// serial_comms_loss raises after the timeout elapses with no new messages and
// clears as soon as traffic resumes (deterministic via an injected clock).
BOOST_AUTO_TEST_CASE(SerialCommsLoss_RaisesAfterTimeout_ClearsOnTraffic)
{
	boost::asio::io_context io;
	Options::Alerting::AlertingSettings settings;
	settings.comms_timeout_seconds = 60;

	AlertMonitor monitor(io, *this, settings);
	SinkRecorder rec;
	monitor.AddSink(rec.AsSink());

	Find<Kernel::PreferencesHub>()->AlertCommsTimeoutSeconds = 60;

	std::int64_t now = 1000;
	monitor.SetClock([&now] { return now; });

	auto stats = Find<Kernel::StatisticsHub>();

	// Start establishes the baseline at t=1000 with zero messages.
	monitor.Start();
	BOOST_CHECK(!monitor.IsRaised(ConditionKeys::SerialCommsLoss));

	// Timeout elapses with no new traffic -> raise.
	now = 1000 + 60;
	monitor.EvaluateSerialCommsLoss();
	BOOST_CHECK(monitor.IsRaised(ConditionKeys::SerialCommsLoss));
	BOOST_CHECK_EQUAL(rec.CountFor(ConditionKeys::SerialCommsLoss), 1u);

	// New traffic -> clear.
	stats->MessageCounts[Messages::JandyMessageIds::AQUARITE_Percent] += 1u;
	now = 1000 + 70;
	monitor.EvaluateSerialCommsLoss();
	BOOST_CHECK(!monitor.IsRaised(ConditionKeys::SerialCommsLoss));
	BOOST_CHECK_EQUAL(rec.CountFor(ConditionKeys::SerialCommsLoss), 2u);

	monitor.Stop();
}

// With separate equipment, each body has its own pump and its own current temperature.
BOOST_AUTO_TEST_CASE(TemperatureStale_SeparateEquipment_ChecksEachBody)
{
	boost::asio::io_context io;
	Options::Alerting::AlertingSettings settings;
	AlertMonitor monitor(io, *this, settings);
	SinkRecorder rec;
	monitor.AddSink(rec.AsSink());
	std::int64_t now = 1000;
	monitor.SetClock([&now] { return now; });

	auto data_hub = Find<Kernel::DataHub>();
	const auto add_pump = [&data_hub](const std::string& label)
	{
		using namespace Kernel::AuxillaryTraitsTypes;
		auto pump = std::make_shared<Kernel::AuxillaryDevice>(AuxillaryTypes::Pump, label);
		pump->AuxillaryTraits.Set(PumpStatusTrait{}, Kernel::PumpStatuses::Running);
		data_hub->Devices.Add(pump);
		return pump;
	};
	add_pump("Pool Pump");
	const auto spa_pump = add_pump("Spa Pump");
	data_hub->ApplyPoolConfiguration(Kernel::PoolConfigurations::DualBody_DualEquipment);
	data_hub->SpaTemp(Kernel::Temperature::ConvertToTemperatureInCelsius(38.0));
	data_hub->TemperatureStalenessThreshold = std::chrono::seconds(-1);

	monitor.EvaluateTemperatureStale();
	now += 120;
	monitor.EvaluateTemperatureStale();
	BOOST_REQUIRE(monitor.IsRaised(ConditionKeys::TemperatureStale));
	BOOST_CHECK_EQUAL("spa", rec.transitions.back().params.at("body").get<std::string>());

	// The pool pump still runs, but it does not circulate the spa.
	spa_pump->AuxillaryTraits.Set(Kernel::AuxillaryTraitsTypes::PumpStatusTrait{}, Kernel::PumpStatuses::Off);
	monitor.EvaluateTemperatureStale();
	BOOST_CHECK(!monitor.IsRaised(ConditionKeys::TemperatureStale));
}

// The spa heater runs, but the water does not become warmer. A heater that the panel switches with a
// relay cannot report a fault, so this is the only sign.
BOOST_AUTO_TEST_CASE(SpaNotWarming_RaisesAfterHalfAnHourWithoutARise)
{
	using namespace Kernel::AuxillaryTraitsTypes;
	boost::asio::io_context io;
	Options::Alerting::AlertingSettings settings;
	AlertMonitor monitor(io, *this, settings);
	SinkRecorder rec;
	monitor.AddSink(rec.AsSink());
	std::int64_t now = 1000;
	monitor.SetClock([&now] { return now; });

	auto data_hub = Find<Kernel::DataHub>();
	auto heater = std::make_shared<Kernel::AuxillaryDevice>(AuxillaryTypes::Heater, "Spa Heat");
	heater->AuxillaryTraits.Set(BodyOfWaterTrait{}, Kernel::BodyOfWaterIds::Spa);
	heater->AuxillaryTraits.Set(HeaterStatusTrait{}, Kernel::HeaterStatuses::Heating);
	data_hub->Devices.Add(heater);
	data_hub->ApplyPoolConfiguration(Kernel::PoolConfigurations::DualBody_SharedEquipment);
	data_hub->SetCirculationMode(Kernel::CirculationModes::Spa);
	data_hub->TemperatureStalenessThreshold = std::chrono::seconds(600);
	data_hub->SpaTempSetpoint(Kernel::Temperature::ConvertToTemperatureInCelsius(38.0));

	const auto at = [&](std::int64_t seconds, double celsius)
	{
		now += seconds;
		data_hub->SpaTemp(Kernel::Temperature::ConvertToTemperatureInCelsius(celsius));
		monitor.EvaluateSpaNotWarming();
		return monitor.IsRaised(ConditionKeys::SpaNotWarming);
	};

	// Hot water from the pipes first, and then the water of the spa.
	BOOST_CHECK(!at(0, 33.0));
	BOOST_CHECK(!at(60, 28.0));

	// Each rise starts the wait again.
	BOOST_CHECK(!at(1500, 29.0));
	BOOST_CHECK(!at(1799, 29.0));
	BOOST_CHECK(at(1, 29.0));
	BOOST_REQUIRE_EQUAL(rec.CountFor(ConditionKeys::SpaNotWarming), 1u);
	BOOST_CHECK_EQUAL(30, rec.transitions.back().params.at("minutes").get<int>());

	// The water becomes warmer.
	BOOST_CHECK(!at(60, 30.0));
	BOOST_CHECK(at(1800, 30.0));

	// A heater that is off or waits does not warm the water.
	heater->AuxillaryTraits.Set(HeaterStatusTrait{}, Kernel::HeaterStatuses::Enabled);
	BOOST_CHECK(!at(1, 30.0));
	BOOST_CHECK(!at(3600, 30.0));

	// The time starts again with the heater.
	heater->AuxillaryTraits.Set(HeaterStatusTrait{}, Kernel::HeaterStatuses::Heating);
	BOOST_CHECK(!at(1, 30.0));
	BOOST_CHECK(at(1800, 30.0));

	// The water goes to the pool.
	data_hub->SetCirculationMode(Kernel::CirculationModes::Pool);
	BOOST_CHECK(!at(1, 30.0));

	// A spa at its set point does not need to become warmer.
	data_hub->SetCirculationMode(Kernel::CirculationModes::Spa);
	BOOST_CHECK(!at(1, 37.0));
	BOOST_CHECK(!at(3600, 37.0));
}

// With separate equipment, the spa heats only while its own pump runs.
BOOST_AUTO_TEST_CASE(SpaNotWarming_SeparateEquipment_NeedsTheSpaPump)
{
	using namespace Kernel::AuxillaryTraitsTypes;
	boost::asio::io_context io;
	Options::Alerting::AlertingSettings settings;
	AlertMonitor monitor(io, *this, settings);
	std::int64_t now = 1000;
	monitor.SetClock([&now] { return now; });

	auto data_hub = Find<Kernel::DataHub>();
	const auto add_pump = [&data_hub](const std::string& label, Kernel::PumpStatuses status)
	{
		auto pump = std::make_shared<Kernel::AuxillaryDevice>(AuxillaryTypes::Pump, label);
		pump->AuxillaryTraits.Set(PumpStatusTrait{}, status);
		data_hub->Devices.Add(pump);
		return pump;
	};
	add_pump("Pool Pump", Kernel::PumpStatuses::Running);
	const auto spa_pump = add_pump("Spa Pump", Kernel::PumpStatuses::Off);
	auto heater = std::make_shared<Kernel::AuxillaryDevice>(AuxillaryTypes::Heater, "Spa Heat");
	heater->AuxillaryTraits.Set(BodyOfWaterTrait{}, Kernel::BodyOfWaterIds::Spa);
	heater->AuxillaryTraits.Set(HeaterStatusTrait{}, Kernel::HeaterStatuses::Heating);
	data_hub->Devices.Add(heater);
	data_hub->ApplyPoolConfiguration(Kernel::PoolConfigurations::DualBody_DualEquipment);
	data_hub->TemperatureStalenessThreshold = std::chrono::seconds(600);
	data_hub->SpaTemp(Kernel::Temperature::ConvertToTemperatureInCelsius(28.0));

	monitor.EvaluateSpaNotWarming();
	now += 3600;
	monitor.EvaluateSpaNotWarming();
	BOOST_CHECK(!monitor.IsRaised(ConditionKeys::SpaNotWarming));

	spa_pump->AuxillaryTraits.Set(PumpStatusTrait{}, Kernel::PumpStatuses::Running);
	monitor.EvaluateSpaNotWarming();
	now += 1800;
	monitor.EvaluateSpaNotWarming();
	BOOST_CHECK(monitor.IsRaised(ConditionKeys::SpaNotWarming));
}

// temperature_stale raises only for the UNEXPECTED flavour of staleness: the
// pump is running (so the active body's sensor should be reporting) yet the
// reading is older than the staleness threshold.  Pump-off staleness is the
// nightly normal — the UI ages the reading quietly and no alert may fire.
BOOST_AUTO_TEST_CASE(TemperatureStale_RaisesOnlyWhilePumpRunning)
{
	boost::asio::io_context io;
	Options::Alerting::AlertingSettings settings;

	AlertMonitor monitor(io, *this, settings);
	SinkRecorder rec;
	monitor.AddSink(rec.AsSink());

	std::int64_t now = 1000;
	monitor.SetClock([&now] { return now; });
	auto data_hub = Find<Kernel::DataHub>();

	// A filter pump, currently running.
	auto pump = std::make_shared<Kernel::AuxillaryDevice>();
	{
		using namespace Kernel::AuxillaryTraitsTypes;
		pump->AuxillaryTraits.Set(AuxillaryTypeTrait{}, AuxillaryTypes::Pump);
		pump->AuxillaryTraits.Set(LabelTrait{}, LabelTrait::COMMON_LABEL_FILTER_PUMP);
		pump->AuxillaryTraits.Set(PumpTypeTrait{}, Kernel::PumpTypes::FilterCirculation);
		pump->AuxillaryTraits.Set(PumpStatusTrait{}, Kernel::PumpStatuses::Running);
	}
	data_hub->Devices.Add(pump);

	// Pump running but NO reading ever received -> not raised (*IsStale() is pure
	// age and false for a never-set reading; total silence is serial_comms_loss).
	monitor.EvaluateTemperatureStale();
	BOOST_CHECK(!monitor.IsRaised(ConditionKeys::TemperatureStale));
	BOOST_CHECK_EQUAL(rec.CountFor(ConditionKeys::TemperatureStale), 0u);

	// A pool reading exists and the threshold is negative, so it is instantly
	// "older than the threshold" without the test having to sleep.
	data_hub->PoolTemp(Kernel::Temperature::ConvertToTemperatureInCelsius(27.0));
	data_hub->TemperatureStalenessThreshold = std::chrono::seconds(-1);
	monitor.EvaluateTemperatureStale();

	// Not at once: the first reading arrives some seconds after the pump starts.
	now += 119;
	monitor.EvaluateTemperatureStale();
	BOOST_CHECK(!monitor.IsRaised(ConditionKeys::TemperatureStale));
	now += 1;
	monitor.EvaluateTemperatureStale();
	BOOST_CHECK(monitor.IsRaised(ConditionKeys::TemperatureStale));
	BOOST_REQUIRE_EQUAL(rec.CountFor(ConditionKeys::TemperatureStale), 1u);
	BOOST_CHECK_EQUAL("pool", rec.transitions.back().params.at("body").get<std::string>());

	// Pump stops -> the same staleness becomes the EXPECTED flavour -> clears.
	pump->AuxillaryTraits.Set(Kernel::AuxillaryTraitsTypes::PumpStatusTrait{}, Kernel::PumpStatuses::Off);
	monitor.EvaluateTemperatureStale();
	BOOST_CHECK(!monitor.IsRaised(ConditionKeys::TemperatureStale));
	BOOST_CHECK_EQUAL(rec.CountFor(ConditionKeys::TemperatureStale), 2u);

	// Pump resumes with a sane threshold and the reading fresh again -> stays clear.
	pump->AuxillaryTraits.Set(Kernel::AuxillaryTraitsTypes::PumpStatusTrait{}, Kernel::PumpStatuses::Running);
	data_hub->TemperatureStalenessThreshold = std::chrono::seconds(600);
	data_hub->PoolTemp(Kernel::Temperature::ConvertToTemperatureInCelsius(27.5));
	monitor.EvaluateTemperatureStale();
	BOOST_CHECK(!monitor.IsRaised(ConditionKeys::TemperatureStale));
	BOOST_CHECK_EQUAL(rec.CountFor(ConditionKeys::TemperatureStale), 2u);   // no new transition
}

// In spa mode the ACTIVE body is the spa: a stale spa reading raises (body=spa)
// even though the pool reading is absent, and a stale POOL reading is ignored.
BOOST_AUTO_TEST_CASE(TemperatureStale_FollowsActiveBody)
{
	boost::asio::io_context io;
	Options::Alerting::AlertingSettings settings;

	AlertMonitor monitor(io, *this, settings);
	SinkRecorder rec;
	monitor.AddSink(rec.AsSink());

	std::int64_t now = 1000;
	monitor.SetClock([&now] { return now; });
	auto data_hub = Find<Kernel::DataHub>();

	auto pump = std::make_shared<Kernel::AuxillaryDevice>();
	{
		using namespace Kernel::AuxillaryTraitsTypes;
		pump->AuxillaryTraits.Set(AuxillaryTypeTrait{}, AuxillaryTypes::Pump);
		pump->AuxillaryTraits.Set(LabelTrait{}, LabelTrait::COMMON_LABEL_FILTER_PUMP);
		pump->AuxillaryTraits.Set(PumpTypeTrait{}, Kernel::PumpTypes::FilterCirculation);
		pump->AuxillaryTraits.Set(PumpStatusTrait{}, Kernel::PumpStatuses::Running);
	}
	data_hub->Devices.Add(pump);

	data_hub->CirculationMode = Kernel::CirculationModes::Spa;
	data_hub->TemperatureStalenessThreshold = std::chrono::seconds(-1);

	// Only the POOL reading exists (and is stale) -> ignored while the spa is active.
	data_hub->PoolTemp(Kernel::Temperature::ConvertToTemperatureInCelsius(27.0));
	monitor.EvaluateTemperatureStale();
	BOOST_CHECK(!monitor.IsRaised(ConditionKeys::TemperatureStale));

	// A (stale) SPA reading appears -> raises, naming the spa.
	data_hub->SpaTemp(Kernel::Temperature::ConvertToTemperatureInCelsius(36.0));
	monitor.EvaluateTemperatureStale();
	now += 120;
	monitor.EvaluateTemperatureStale();
	BOOST_CHECK(monitor.IsRaised(ConditionKeys::TemperatureStale));
	BOOST_CHECK_EQUAL("spa", rec.transitions.back().params.at("body").get<std::string>());
}

// While already raised and still below threshold, re-evaluating produces no new
// transition (the raise branch is guarded by !currently_raised) — latching holds.
BOOST_AUTO_TEST_CASE(SaltLow_StaysRaisedWhileStillBelow_NoNewTransition)
{
	boost::asio::io_context io;
	Options::Alerting::AlertingSettings settings;
	settings.salt_low_ppm = 2600;

	AlertMonitor monitor(io, *this, settings);
	SinkRecorder rec;
	monitor.AddSink(rec.AsSink());

	Find<Kernel::PreferencesHub>()->AlertSaltLowPpm = 2600;
	auto data_hub = Find<Kernel::DataHub>();

	data_hub->SaltLevel(2000 * Units::ppm);
	monitor.EvaluateSaltLow();
	BOOST_REQUIRE_EQUAL(rec.CountFor(ConditionKeys::SaltLow), 1u);

	// A second, still-low reading: already raised, so neither branch fires again.
	data_hub->SaltLevel(1900 * Units::ppm);
	monitor.EvaluateSaltLow();
	BOOST_CHECK(monitor.IsRaised(ConditionKeys::SaltLow));
	BOOST_CHECK_EQUAL(rec.CountFor(ConditionKeys::SaltLow), 1u);   // no new edge
}

// No chlorinator present clears (and never raises) both the warning and the fault
// conditions — the empty()-guard clear branch of each evaluator.
BOOST_AUTO_TEST_CASE(Chlorinator_NoDevicePresent_ClearsWarningAndFault)
{
	boost::asio::io_context io;
	Options::Alerting::AlertingSettings settings;

	AlertMonitor monitor(io, *this, settings);
	SinkRecorder rec;
	monitor.AddSink(rec.AsSink());

	// No chlorinator on the DataHub at all: both evaluators take the "no chlorinator
	// present" clear path and never latch.
	monitor.EvaluateChlorinatorWarning();
	monitor.EvaluateChlorinatorFault();

	BOOST_CHECK(!monitor.IsRaised(ConditionKeys::ChlorinatorWarning));
	BOOST_CHECK(!monitor.IsRaised(ConditionKeys::ChlorinatorFault));
	// Starting from the cleared baseline, no transition is emitted for either.
	BOOST_CHECK_EQUAL(rec.CountFor(ConditionKeys::ChlorinatorWarning), 0u);
	BOOST_CHECK_EQUAL(rec.CountFor(ConditionKeys::ChlorinatorFault), 0u);
}

// A chlorinator present but carrying NO health trait leaves both conditions clear:
// warning maps to nullopt (no label) and fault stays false (health absent).
BOOST_AUTO_TEST_CASE(Chlorinator_NoHealthTrait_StaysClear)
{
	boost::asio::io_context io;
	Options::Alerting::AlertingSettings settings;

	AlertMonitor monitor(io, *this, settings);
	SinkRecorder rec;
	monitor.AddSink(rec.AsSink());

	using namespace Kernel::AuxillaryTraitsTypes;
	auto chlor = std::make_shared<Kernel::AuxillaryDevice>();
	chlor->AuxillaryTraits.Set(AuxillaryTypeTrait{}, AuxillaryTypes::Chlorinator);
	chlor->AuxillaryTraits.Set(LabelTrait{}, std::string{ "AquaPure" });
	// Deliberately NO ChlorinatorHealthTrait -> TryGet returns nullopt.
	Find<Kernel::DataHub>()->Devices.Add(chlor);

	monitor.EvaluateChlorinatorWarning();
	monitor.EvaluateChlorinatorFault();

	BOOST_CHECK(!monitor.IsRaised(ConditionKeys::ChlorinatorWarning));
	BOOST_CHECK(!monitor.IsRaised(ConditionKeys::ChlorinatorFault));
}

// A health value that is neither a warning nor a hard fault (e.g. TurningOff)
// leaves both conditions clear: ChlorinatorWarningLabel returns nullopt and
// IsChlorinatorFault is false.
BOOST_AUTO_TEST_CASE(Chlorinator_NonWarningNonFaultHealth_StaysClear)
{
	boost::asio::io_context io;
	Options::Alerting::AlertingSettings settings;

	AlertMonitor monitor(io, *this, settings);
	SinkRecorder rec;
	monitor.AddSink(rec.AsSink());

	auto data_hub = Find<Kernel::DataHub>();
	auto chlor = MakeChlorinator(Kernel::ChlorinatorHealth::TurningOff);
	data_hub->Devices.Add(chlor);

	monitor.EvaluateChlorinatorWarning();
	monitor.EvaluateChlorinatorFault();

	BOOST_CHECK(!monitor.IsRaised(ConditionKeys::ChlorinatorWarning));
	BOOST_CHECK(!monitor.IsRaised(ConditionKeys::ChlorinatorFault));
}

// EvaluateAll fans out to every individual evaluator in one call — driving it with
// a Service-mode DataHub proves the aggregate dispatch reaches service_mode (and
// the other evaluators run without throwing on the shared hub).
BOOST_AUTO_TEST_CASE(EvaluateAll_DispatchesToEveryEvaluator)
{
	boost::asio::io_context io;
	Options::Alerting::AlertingSettings settings;

	AlertMonitor monitor(io, *this, settings);
	SinkRecorder rec;
	monitor.AddSink(rec.AsSink());

	Find<Kernel::DataHub>()->Mode(Kernel::EquipmentMode::Service);

	BOOST_CHECK_NO_THROW(monitor.EvaluateAll());
	BOOST_CHECK(monitor.IsRaised(ConditionKeys::ServiceMode));
}

// serial_comms_loss does nothing before a baseline is established: with the
// monitor never Started, m_HaveCommsBaseline is false and the evaluator returns.
BOOST_AUTO_TEST_CASE(SerialCommsLoss_NoBaseline_IsNoOp)
{
	boost::asio::io_context io;
	Options::Alerting::AlertingSettings settings;

	AlertMonitor monitor(io, *this, settings);
	SinkRecorder rec;
	monitor.AddSink(rec.AsSink());

	std::int64_t now = 1000;
	monitor.SetClock([&now] { return now; });

	// Never Started -> no comms baseline -> the evaluator takes its early return.
	now = 1'000'000;
	monitor.EvaluateSerialCommsLoss();
	BOOST_CHECK(!monitor.IsRaised(ConditionKeys::SerialCommsLoss));
	BOOST_CHECK_EQUAL(rec.CountFor(ConditionKeys::SerialCommsLoss), 0u);
}

// replies_paused follows the pause that the Jandy layer reports.
BOOST_AUTO_TEST_CASE(RepliesPaused_TracksThePause)
{
	boost::asio::io_context io;
	Options::Alerting::AlertingSettings settings;

	AlertMonitor monitor(io, *this, settings);
	SinkRecorder rec;
	monitor.AddSink(rec.AsSink());

	auto data_hub = Find<Kernel::DataHub>();

	data_hub->RepliesPausedFor = std::chrono::seconds(120);
	monitor.EvaluateRepliesPaused();
	BOOST_REQUIRE(monitor.IsRaised(ConditionKeys::RepliesPaused));
	BOOST_CHECK_EQUAL(120, rec.transitions.back().params.at("seconds").get<int>());

	data_hub->RepliesPausedFor.reset();
	monitor.EvaluateRepliesPaused();
	BOOST_CHECK(!monitor.IsRaised(ConditionKeys::RepliesPaused));
	BOOST_CHECK_EQUAL(rec.CountFor(ConditionKeys::RepliesPaused), 2u);
}

// iaqualink_stuck: the panel is in Auto, but still shows the service page to the iAqualink.
BOOST_AUTO_TEST_CASE(IAqualinkStuck_RaisesAfterServiceModeEnds_ClearsWithTheNextStatus)
{
	boost::asio::io_context io;
	Options::Alerting::AlertingSettings settings;

	AlertMonitor monitor(io, *this, settings);
	SinkRecorder rec;
	monitor.AddSink(rec.AsSink());

	std::int64_t now = 1000;
	monitor.SetClock([&] { return now; });

	auto data_hub = Find<Kernel::DataHub>();
	const auto page_time = Kernel::DataHub::MenuClock::now();

	// In service mode, the page is correct.
	data_hub->Mode(Kernel::EquipmentMode::Service);
	data_hub->NoteIAqualinkServicePage(page_time);
	monitor.EvaluateIAqualinkStuck();
	now += AlertMonitor::IAQUALINK_STUCK_DELAY_SECONDS;
	monitor.EvaluateIAqualinkStuck();
	BOOST_CHECK(!monitor.IsRaised(ConditionKeys::IAqualinkStuck));

	data_hub->Mode(Kernel::EquipmentMode::Normal);
	monitor.EvaluateIAqualinkStuck();
	now += AlertMonitor::IAQUALINK_STUCK_DELAY_SECONDS - 1;
	monitor.EvaluateIAqualinkStuck();
	BOOST_CHECK(!monitor.IsRaised(ConditionKeys::IAqualinkStuck));
	now += 1;
	monitor.EvaluateIAqualinkStuck();
	BOOST_CHECK(monitor.IsRaised(ConditionKeys::IAqualinkStuck));

	data_hub->NoteIAqualinkStatus(page_time + std::chrono::seconds(1));
	monitor.EvaluateIAqualinkStuck();
	BOOST_CHECK(!monitor.IsRaised(ConditionKeys::IAqualinkStuck));
	BOOST_CHECK_EQUAL(rec.CountFor(ConditionKeys::IAqualinkStuck), 2u);
}

// panel_clock_wrong: a difference that continues raises the alert, and one that is small enough
// clears it.
BOOST_AUTO_TEST_CASE(PanelClock_RaisesForAContinuousDifference_ClearsWithHysteresis)
{
	using std::chrono::minutes;

	boost::asio::io_context io;
	Options::Alerting::AlertingSettings settings;

	AlertMonitor monitor(io, *this, settings);
	SinkRecorder rec;
	monitor.AddSink(rec.AsSink());

	const auto start = std::chrono::system_clock::now();
	std::int64_t elapsed_seconds = 0;
	monitor.SetClock([&] { return static_cast<std::int64_t>(std::chrono::system_clock::to_time_t(start)) + elapsed_seconds; });

	auto data_hub = Find<Kernel::DataHub>();
	const auto read_clock = [&](minutes difference)
		{
			const auto read_at = start + std::chrono::seconds(elapsed_seconds);
			data_hub->NotePanelClock({}, read_at);
			data_hub->NotePanelClock(data_hub->PanelClock->LocalTime + difference, read_at);
			monitor.EvaluatePanelClock();
		};

	// Nothing is known yet.
	monitor.EvaluatePanelClock();
	BOOST_CHECK(!monitor.IsRaised(ConditionKeys::PanelClockWrong));

	// The panel did not change to daylight saving time: one hour behind.
	read_clock(minutes(-60));
	BOOST_CHECK(!monitor.IsRaised(ConditionKeys::PanelClockWrong));

	elapsed_seconds += AlertMonitor::PANEL_CLOCK_GRACE_SECONDS;
	read_clock(minutes(-60));
	BOOST_REQUIRE(monitor.IsRaised(ConditionKeys::PanelClockWrong));
	BOOST_CHECK_EQUAL(-60, rec.transitions.back().params.at("difference_minutes").get<int>());
	BOOST_CHECK(rec.transitions.back().params.contains("panel_time"));
	BOOST_CHECK(rec.transitions.back().params.contains("local_time"));

	read_clock(minutes(-4));
	BOOST_CHECK(monitor.IsRaised(ConditionKeys::PanelClockWrong));

	read_clock(minutes(3));
	BOOST_CHECK(!monitor.IsRaised(ConditionKeys::PanelClockWrong));
	BOOST_CHECK_EQUAL(rec.CountFor(ConditionKeys::PanelClockWrong), 2u);
}

BOOST_AUTO_TEST_CASE(PanelClock_ShortOrOldDifference_DoesNotRaise)
{
	using std::chrono::minutes;

	boost::asio::io_context io;
	Options::Alerting::AlertingSettings settings;

	AlertMonitor monitor(io, *this, settings);

	const auto start = std::chrono::system_clock::now();
	std::int64_t elapsed_seconds = 0;
	monitor.SetClock([&] { return static_cast<std::int64_t>(std::chrono::system_clock::to_time_t(start)) + elapsed_seconds; });

	auto data_hub = Find<Kernel::DataHub>();
	const auto read_clock = [&](minutes difference)
		{
			const auto read_at = start + std::chrono::seconds(elapsed_seconds);
			data_hub->NotePanelClock({}, read_at);
			data_hub->NotePanelClock(data_hub->PanelClock->LocalTime + difference, read_at);
			monitor.EvaluatePanelClock();
		};

	// The difference goes away before the grace period ends, and then starts again.
	read_clock(minutes(60));
	elapsed_seconds += AlertMonitor::PANEL_CLOCK_GRACE_SECONDS / 2;
	read_clock(minutes(0));
	elapsed_seconds += AlertMonitor::PANEL_CLOCK_GRACE_SECONDS;
	read_clock(minutes(60));
	BOOST_CHECK(!monitor.IsRaised(ConditionKeys::PanelClockWrong));

	// The panel sends no more times.
	elapsed_seconds += AlertMonitor::PANEL_CLOCK_MAX_AGE_SECONDS + 1;
	monitor.EvaluatePanelClock();
	BOOST_CHECK(!monitor.IsRaised(ConditionKeys::PanelClockWrong));
}

// BuildStateJson reports every catalogue condition as a "true"/"false" string
// matching the latched state (read by the HA binary_sensors).
BOOST_AUTO_TEST_CASE(BuildStateJson_ReflectsLatchedState)
{
	boost::asio::io_context io;
	Options::Alerting::AlertingSettings settings;

	AlertMonitor monitor(io, *this, settings);

	Find<Kernel::DataHub>()->Mode(Kernel::EquipmentMode::Service);
	monitor.EvaluateServiceMode();

	auto state = monitor.BuildStateJson();
	BOOST_CHECK_EQUAL(state[std::string{ ConditionKeys::ServiceMode }], "true");
	BOOST_CHECK_EQUAL(state[std::string{ ConditionKeys::TimeoutMode }], "false");
	BOOST_CHECK_EQUAL(state[std::string{ ConditionKeys::SaltLow }], "false");
	BOOST_CHECK_EQUAL(state[std::string{ ConditionKeys::ChlorinatorFault }], "false");
	BOOST_CHECK_EQUAL(state[std::string{ ConditionKeys::ChlorinatorWarning }], "false");
	BOOST_CHECK_EQUAL(state[std::string{ ConditionKeys::HeaterFault }], "false");
	BOOST_CHECK_EQUAL(state[std::string{ ConditionKeys::SerialCommsLoss }], "false");
	BOOST_CHECK_EQUAL(state[std::string{ ConditionKeys::TemperatureStale }], "false");
	BOOST_CHECK_EQUAL(state[std::string{ ConditionKeys::DeviceLostComms }], "false");
	BOOST_CHECK_EQUAL(state[std::string{ ConditionKeys::RepliesPaused }], "false");
	BOOST_CHECK_EQUAL(state[std::string{ ConditionKeys::PanelClockWrong }], "false");
}

// AddSink ignores a null sink: the guard drops it, so a subsequent transition is
// delivered only to the real sinks (no crash from invoking an empty std::function).
BOOST_AUTO_TEST_CASE(AddSink_NullSink_IsIgnored)
{
	boost::asio::io_context io;
	Options::Alerting::AlertingSettings settings;

	AlertMonitor monitor(io, *this, settings);

	// A default-constructed (empty) Sink is dropped by the guard in AddSink.
	monitor.AddSink(AlertMonitor::Sink{});

	// A real sink added afterwards still receives transitions, proving the null one
	// was skipped rather than stored-and-invoked (which would have crashed).
	SinkRecorder rec;
	monitor.AddSink(rec.AsSink());

	Find<Kernel::DataHub>()->Mode(Kernel::EquipmentMode::Service);
	monitor.EvaluateServiceMode();

	BOOST_CHECK(monitor.IsRaised(ConditionKeys::ServiceMode));
	BOOST_CHECK_EQUAL(rec.CountFor(ConditionKeys::ServiceMode), 1u);
}

// IsRaised returns false for a condition key that is not in the latch map at all
// (an unknown key never seeded by the catalogue) — the map-miss branch.
BOOST_AUTO_TEST_CASE(IsRaised_UnknownKey_ReturnsFalse)
{
	boost::asio::io_context io;
	Options::Alerting::AlertingSettings settings;

	AlertMonitor monitor(io, *this, settings);

	BOOST_CHECK(!monitor.IsRaised("not_a_real_condition_key"));
}

// Start() wires the DataHub and EquipmentHub signals to EvaluateAll: firing either
// signal after Start() re-evaluates every condition (proven here by observing the
// service_mode edge that a fired signal produces).
BOOST_AUTO_TEST_CASE(Start_SubscribesHubSignals_EvaluateOnFire)
{
	boost::asio::io_context io;
	Options::Alerting::AlertingSettings settings;

	AlertMonitor monitor(io, *this, settings);
	SinkRecorder rec;
	monitor.AddSink(rec.AsSink());

	std::int64_t now = 5000;
	monitor.SetClock([&now] { return now; });

	auto data_hub = Find<Kernel::DataHub>();
	auto equipment_hub = Find<Kernel::EquipmentHub>();

	monitor.Start();

	// Put the controller into Service mode, then fire the DataHub config signal; the
	// subscription lambda installed by Start() calls EvaluateAll(), raising service_mode.
	// The AlertMonitor lambda ignores the event payload, so a null shared_ptr is fine.
	data_hub->Mode(Kernel::EquipmentMode::Service);
	data_hub->ConfigUpdateSignal(nullptr);
	BOOST_CHECK(monitor.IsRaised(ConditionKeys::ServiceMode));
	BOOST_REQUIRE_EQUAL(rec.CountFor(ConditionKeys::ServiceMode), 1u);

	// Leaving Service mode and firing the EquipmentHub signal re-evaluates and clears it,
	// proving the second subscription lambda is likewise wired.
	data_hub->Mode(Kernel::EquipmentMode::Normal);
	equipment_hub->EquipmentStatusChangeSignal(nullptr);
	BOOST_CHECK(!monitor.IsRaised(ConditionKeys::ServiceMode));
	BOOST_CHECK_EQUAL(rec.CountFor(ConditionKeys::ServiceMode), 2u);

	monitor.Stop();
}

// While an alert stays raised, only the reminder sinks hear about it again.
BOOST_AUTO_TEST_CASE(Reminder_RepeatsWhileRaised)
{
	boost::asio::io_context io;
	Options::Alerting::AlertingSettings settings;
	AlertMonitor monitor(io, *this, settings);

	SinkRecorder rec;
	SinkRecorder reminders;
	monitor.AddSink(rec.AsSink());
	monitor.AddReminderSink(reminders.AsSink());

	std::int64_t now = 1'000'000;
	monitor.SetClock([&now] { return now; });
	Find<Kernel::PreferencesHub>()->AlertWebhookRepeatHours = 24;

	Find<Kernel::DataHub>()->Mode(Kernel::EquipmentMode::Service);
	monitor.EvaluateAll();
	BOOST_REQUIRE_EQUAL(rec.CountFor(ConditionKeys::ServiceMode), 1u);

	now += 24 * 3600 - 1;
	monitor.EvaluateAll();
	BOOST_CHECK(reminders.transitions.empty());

	now += 1;
	monitor.EvaluateAll();
	monitor.EvaluateAll();
	BOOST_REQUIRE_EQUAL(reminders.transitions.size(), 1u);
	BOOST_CHECK(reminders.transitions.front().reminder);
	BOOST_CHECK(reminders.transitions.front().raised);
	BOOST_CHECK_EQUAL(reminders.transitions.front().ts, 1'000'000);   // when it was raised

	now += 24 * 3600;
	monitor.EvaluateAll();
	BOOST_CHECK_EQUAL(reminders.transitions.size(), 2u);

	Find<Kernel::DataHub>()->Mode(Kernel::EquipmentMode::Normal);
	monitor.EvaluateAll();
	now += 48 * 3600;
	monitor.EvaluateAll();
	BOOST_CHECK_EQUAL(reminders.transitions.size(), 2u);
	BOOST_CHECK_EQUAL(rec.CountFor(ConditionKeys::ServiceMode), 2u);
}

BOOST_AUTO_TEST_CASE(Reminder_ZeroHoursDisables)
{
	boost::asio::io_context io;
	Options::Alerting::AlertingSettings settings;
	AlertMonitor monitor(io, *this, settings);
	SinkRecorder reminders;
	monitor.AddReminderSink(reminders.AsSink());

	std::int64_t now = 1'000'000;
	monitor.SetClock([&now] { return now; });
	Find<Kernel::PreferencesHub>()->AlertWebhookRepeatHours = 0;
	Find<Kernel::DataHub>()->Mode(Kernel::EquipmentMode::Service);
	monitor.EvaluateAll();
	now += 1000 * 3600;
	monitor.EvaluateAll();
	BOOST_CHECK(reminders.transitions.empty());
}

BOOST_AUTO_TEST_SUITE_END()

//=============================================================================
// device_lost_comms: one silent device on a bus that is otherwise busy.
//=============================================================================

namespace
{
	class StubDeviceId : public Interfaces::IDeviceIdentifier
	{
	public:
		explicit StubDeviceId(std::uint8_t id) : m_Id(id) {}

	protected:
		bool Equals(const Interfaces::IDeviceIdentifier& other) const override
		{
			const auto* rhs = dynamic_cast<const StubDeviceId*>(&other);
			return (nullptr != rhs) && (m_Id == rhs->m_Id);
		}

	private:
		std::uint8_t m_Id;
	};

	class StubDevice : public Interfaces::IDevice, public Devices::Capabilities::CommsReporting
	{
	public:
		StubDevice(Devices::Capabilities::CommsDeviceKind kind, std::uint8_t id) :
			Interfaces::IDevice(std::make_shared<StubDeviceId>(id)),
			Devices::Capabilities::CommsReporting(kind, id)
		{
		}

		using CommsReporting::ReportCommsActive;
		using CommsReporting::ReportCommsLost;
	};

	struct DeviceCommsFixture : public Test::HubLocatorInjector
	{
		DeviceCommsFixture() :
			monitor(io, *this, settings)
		{
			using namespace Kernel::AuxillaryTraitsTypes;

			monitor.AddSink(rec.AsSink());
			monitor.SetClock([this] { return now; });

			pump = std::make_shared<Kernel::AuxillaryDevice>();
			pump->AuxillaryTraits.Set(AuxillaryTypeTrait{}, AuxillaryTypes::Pump);
			pump->AuxillaryTraits.Set(LabelTrait{}, LabelTrait::COMMON_LABEL_FILTER_PUMP);
			pump->AuxillaryTraits.Set(PumpTypeTrait{}, Kernel::PumpTypes::FilterCirculation);
			Find<Kernel::DataHub>()->Devices.Add(pump);
			SetPump(Kernel::PumpStatuses::Running);

			monitor.Start();
		}

		~DeviceCommsFixture()
		{
			monitor.Stop();
		}

		StubDevice& AddDevice(Devices::Capabilities::CommsDeviceKind kind, std::uint8_t id)
		{
			auto device = std::make_unique<StubDevice>(kind, id);
			auto& ref = *device;
			BOOST_REQUIRE(Find<Kernel::EquipmentHub>()->AddDevice(std::move(device)));
			return ref;
		}

		void SetPump(Kernel::PumpStatuses status)
		{
			pump->AuxillaryTraits.Set(Kernel::AuxillaryTraitsTypes::PumpStatusTrait{}, status);
		}

		// Move the clock forward in 10 s ticks, as the monitor's own timer does.
		void Advance(std::int64_t seconds, bool with_traffic = true)
		{
			for (std::int64_t elapsed = 0; elapsed < seconds; elapsed += 10)
			{
				now += 10;
				if (with_traffic)
				{
					Find<Kernel::StatisticsHub>()->MessageCounts[Messages::JandyMessageIds::Ack] += 1;
				}
				monitor.EvaluateAll();
			}
		}

		std::int64_t now{ 1'000'000 };
		boost::asio::io_context io;
		Options::Alerting::AlertingSettings settings;
		SinkRecorder rec;
		std::shared_ptr<Kernel::AuxillaryDevice> pump;
		AlertMonitor monitor;
	};

	using Devices::Capabilities::CommsDeviceKind;
}

BOOST_FIXTURE_TEST_SUITE(TestSuite_AlertMonitor_DeviceLostComms, DeviceCommsFixture)

BOOST_AUTO_TEST_CASE(SilentDevice_RaisesAfterGrace_AndClearsOnReply)
{
	auto& chlorinator = AddDevice(CommsDeviceKind::Chlorinator, 0x50);
	chlorinator.ReportCommsActive();
	Advance(60);
	BOOST_CHECK(!monitor.IsRaised(ConditionKeys::DeviceLostComms));

	chlorinator.ReportCommsLost();
	Advance(AlertMonitor::DEVICE_COMMS_GRACE_SECONDS);
	BOOST_CHECK(!monitor.IsRaised(ConditionKeys::DeviceLostComms));

	Advance(10);
	BOOST_REQUIRE(monitor.IsRaised(ConditionKeys::DeviceLostComms));
	BOOST_REQUIRE_EQUAL(rec.CountFor(ConditionKeys::DeviceLostComms), 1u);
	BOOST_CHECK_EQUAL(rec.transitions.back().detail, "No reply from: Chlorinator (0x50)");
	BOOST_CHECK_EQUAL(rec.transitions.back().params.dump(), R"({"devices":[{"id":"0x50","kind":"chlorinator"}]})");

	// Latched: no repeat while nothing changes.
	Advance(600);
	BOOST_CHECK_EQUAL(rec.CountFor(ConditionKeys::DeviceLostComms), 1u);

	chlorinator.ReportCommsActive();
	Advance(10);
	BOOST_CHECK(!monitor.IsRaised(ConditionKeys::DeviceLostComms));
	BOOST_REQUIRE_EQUAL(rec.CountFor(ConditionKeys::DeviceLostComms), 2u);
	BOOST_CHECK(!rec.transitions.back().raised);
}

// The controller polls addresses at which nothing is fitted. Those devices never
// reply, so their watchdogs expire, but there is nothing to report as lost.
BOOST_AUTO_TEST_CASE(DeviceThatNeverReplied_NeverRaises)
{
	auto& chemistry = AddDevice(CommsDeviceKind::ChemistryController, 0x80);
	chemistry.ReportCommsLost();
	Advance(3600);
	BOOST_CHECK_EQUAL(rec.CountFor(ConditionKeys::DeviceLostComms), 0u);
}

BOOST_AUTO_TEST_CASE(ShortSilence_DoesNotRaise)
{
	auto& light = AddDevice(CommsDeviceKind::Light, 0xF0);
	light.ReportCommsActive();

	for (int repeat = 0; repeat < 3; ++repeat)
	{
		light.ReportCommsLost();
		Advance(200);
		light.ReportCommsActive();
		Advance(10);
	}
	BOOST_CHECK_EQUAL(rec.CountFor(ConditionKeys::DeviceLostComms), 0u);
}

// A chlorinator can lose power with the filter pump, so silence while the pump is
// off is normal, and the grace period starts when the pump does.
BOOST_AUTO_TEST_CASE(PumpPoweredDevice_SilentWhilePumpOff_DoesNotRaise)
{
	auto& chlorinator = AddDevice(CommsDeviceKind::Chlorinator, 0x50);
	chlorinator.ReportCommsActive();
	chlorinator.ReportCommsLost();

	SetPump(Kernel::PumpStatuses::Off);
	Advance(8 * 3600);
	BOOST_CHECK(!monitor.IsRaised(ConditionKeys::DeviceLostComms));

	SetPump(Kernel::PumpStatuses::Running);
	Advance(AlertMonitor::DEVICE_COMMS_GRACE_SECONDS);
	BOOST_CHECK(!monitor.IsRaised(ConditionKeys::DeviceLostComms));
	Advance(10);
	BOOST_CHECK(monitor.IsRaised(ConditionKeys::DeviceLostComms));

	// The pump stops with the device still silent: the alert stays, so it does not
	// clear and return with every pump cycle.
	SetPump(Kernel::PumpStatuses::Off);
	Advance(3600);
	SetPump(Kernel::PumpStatuses::Running);
	Advance(3600);
	BOOST_CHECK_EQUAL(rec.CountFor(ConditionKeys::DeviceLostComms), 1u);
}

BOOST_AUTO_TEST_CASE(IndependentlyPoweredDevice_RaisesWhilePumpOff)
{
	auto& pump_device = AddDevice(CommsDeviceKind::Pump, 0x60);
	pump_device.ReportCommsActive();
	pump_device.ReportCommsLost();

	SetPump(Kernel::PumpStatuses::Off);
	Advance(AlertMonitor::DEVICE_COMMS_GRACE_SECONDS + 10);
	BOOST_CHECK(monitor.IsRaised(ConditionKeys::DeviceLostComms));
}

// Losing the whole bus is one fault, and serial_comms_loss reports it. When traffic
// resumes, every device gets a full grace period in which to reply.
BOOST_AUTO_TEST_CASE(WholeBusQuiet_RaisesSerialCommsLossOnly)
{
	// Longer than the device grace period, so that suppression cannot depend on
	// serial_comms_loss being raised first.
	Find<Kernel::PreferencesHub>()->AlertCommsTimeoutSeconds = 1200;

	auto& light = AddDevice(CommsDeviceKind::Light, 0xF0);
	light.ReportCommsActive();
	Advance(10);
	light.ReportCommsLost();

	Advance(1800, false);
	BOOST_CHECK(monitor.IsRaised(ConditionKeys::SerialCommsLoss));
	BOOST_CHECK(!monitor.IsRaised(ConditionKeys::DeviceLostComms));

	Advance(100);
	BOOST_CHECK(!monitor.IsRaised(ConditionKeys::SerialCommsLoss));
	BOOST_CHECK(!monitor.IsRaised(ConditionKeys::DeviceLostComms));

	light.ReportCommsActive();
	Advance(600);
	BOOST_CHECK_EQUAL(rec.CountFor(ConditionKeys::DeviceLostComms), 0u);
}

BOOST_AUTO_TEST_CASE(SecondSilentDevice_RaisesAgainWithBoth)
{
	auto& pump_device = AddDevice(CommsDeviceKind::Pump, 0x60);
	auto& light = AddDevice(CommsDeviceKind::Light, 0xF0);
	pump_device.ReportCommsActive();
	light.ReportCommsActive();

	light.ReportCommsLost();
	Advance(400);
	BOOST_REQUIRE_EQUAL(rec.CountFor(ConditionKeys::DeviceLostComms), 1u);

	pump_device.ReportCommsLost();
	Advance(400);
	BOOST_REQUIRE_EQUAL(rec.CountFor(ConditionKeys::DeviceLostComms), 2u);
	BOOST_CHECK(rec.transitions.back().raised);
	BOOST_CHECK_EQUAL(rec.transitions.back().detail, "No reply from: Light (0xf0), Pump (0x60)");

	light.ReportCommsActive();
	Advance(10);
	BOOST_REQUIRE_EQUAL(rec.CountFor(ConditionKeys::DeviceLostComms), 3u);
	BOOST_CHECK(rec.transitions.back().raised);
	BOOST_CHECK_EQUAL(rec.transitions.back().detail, "No reply from: Pump (0x60)");
}

BOOST_FIXTURE_TEST_CASE(Test_AlertMonitor_TurningTheSaltCheckOffClearsItsAlert, Test::HubLocatorInjector)
{
	boost::asio::io_context io;
	Options::Alerting::AlertingSettings settings;
	AlertMonitor monitor(io, *this, settings);

	Find<Kernel::PreferencesHub>()->AlertSaltLowPpm = 2600;
	Find<Kernel::DataHub>()->SaltLevel(2000 * Units::ppm);
	monitor.EvaluateSaltLow();
	BOOST_REQUIRE(monitor.IsRaised(ConditionKeys::SaltLow));

	Find<Kernel::PreferencesHub>()->AlertSaltLowPpm = 0;
	monitor.EvaluateSaltLow();
	BOOST_CHECK(!monitor.IsRaised(ConditionKeys::SaltLow));
}

BOOST_AUTO_TEST_SUITE_END()

//=============================================================================
// heater_fault: what a heater or heat pump on the bus reports about itself.
//=============================================================================

namespace
{
	using Kernel::HeaterFaults;

	class StubHeater : public StubDevice, public Devices::Capabilities::HeaterReporting
	{
	public:
		StubHeater(std::uint8_t id, bool is_heat_pump) :
			StubDevice(CommsDeviceKind::Heater, id),
			m_IsHeatPump(is_heat_pump)
		{
		}

		const std::optional<Kernel::HeaterReport>& Report() const override { return m_Report; }
		bool IsHeatPump() const override { return m_IsHeatPump; }

		void Faults(std::set<HeaterFaults> faults) { m_Report = Kernel::HeaterReport{ .Faults = std::move(faults) }; }
		void Silent() { m_Report.reset(); }

	private:
		bool m_IsHeatPump;
		std::optional<Kernel::HeaterReport> m_Report;
	};

	struct HeaterFaultFixture : public DeviceCommsFixture
	{
		StubHeater& AddHeater(std::uint8_t id, bool is_heat_pump)
		{
			auto device = std::make_unique<StubHeater>(id, is_heat_pump);
			auto& ref = *device;
			BOOST_REQUIRE(Find<Kernel::EquipmentHub>()->AddDevice(std::move(device)));
			return ref;
		}
	};
}

BOOST_FIXTURE_TEST_SUITE(TestSuite_AlertMonitor_HeaterFault, HeaterFaultFixture)

// The panel has no entry for this heat pump, and the alert does not need one.
BOOST_AUTO_TEST_CASE(Fault_RaisesAfterTheDelay_AndClearsWhenItIsGone)
{
	auto& heat_pump = AddHeater(0x70, true);
	Advance(60);
	heat_pump.Faults({});
	Advance(60);
	BOOST_CHECK_EQUAL(rec.CountFor(ConditionKeys::HeaterFault), 0u);

	heat_pump.Faults({ HeaterFaults::LowRefrigerantPressure, HeaterFaults::WaterSensorOpen });
	Advance(AlertMonitor::HEATER_FAULT_DELAY_SECONDS);
	BOOST_CHECK(!monitor.IsRaised(ConditionKeys::HeaterFault));

	Advance(10);
	BOOST_REQUIRE(monitor.IsRaised(ConditionKeys::HeaterFault));
	BOOST_CHECK_EQUAL(rec.transitions.back().detail, "Heat pump (0x70): Water sensor open, Low refrigerant pressure");
	BOOST_CHECK_EQUAL(rec.transitions.back().params.dump(), R"({"heaters":[{"faults":["WaterSensorOpen","LowRefrigerantPressure"],"id":"0x70","kind":"heat_pump"}]})");

	Advance(600);
	BOOST_CHECK_EQUAL(rec.CountFor(ConditionKeys::HeaterFault), 1u);

	heat_pump.Faults({});
	Advance(10);
	BOOST_CHECK(!monitor.IsRaised(ConditionKeys::HeaterFault));
	BOOST_CHECK_EQUAL(rec.CountFor(ConditionKeys::HeaterFault), 2u);
}

BOOST_AUTO_TEST_CASE(ShortFault_DoesNotRaise)
{
	auto& heater = AddHeater(0x68, false);
	for (int repeat = 0; repeat < 3; ++repeat)
	{
		heater.Faults({ HeaterFaults::PressureSwitch });
		Advance(20);
		heater.Faults({});
		Advance(20);
	}
	BOOST_CHECK_EQUAL(rec.CountFor(ConditionKeys::HeaterFault), 0u);
}

// Silence does not show that the fault is gone. A fault that is not alerted yet is dropped.
BOOST_AUTO_TEST_CASE(SilentHeater_KeepsARaisedAlert_ButRaisesNone)
{
	auto& heater = AddHeater(0x68, false);
	heater.Faults({ HeaterFaults::HighLimit });
	Advance(20);
	heater.Silent();
	Advance(600);
	BOOST_CHECK_EQUAL(rec.CountFor(ConditionKeys::HeaterFault), 0u);

	heater.Faults({ HeaterFaults::HighLimit });
	Advance(AlertMonitor::HEATER_FAULT_DELAY_SECONDS + 10);
	BOOST_REQUIRE(monitor.IsRaised(ConditionKeys::HeaterFault));

	heater.Silent();
	Advance(600);
	heater.Faults({ HeaterFaults::HighLimit });
	Advance(10);
	BOOST_CHECK(monitor.IsRaised(ConditionKeys::HeaterFault));
	BOOST_CHECK_EQUAL(rec.CountFor(ConditionKeys::HeaterFault), 1u);

	heater.Faults({});
	Advance(10);
	BOOST_CHECK(!monitor.IsRaised(ConditionKeys::HeaterFault));
}

BOOST_AUTO_TEST_CASE(TwoHeaters_TheListIsSentAgainWhenItChanges)
{
	auto& gas = AddHeater(0x68, false);
	auto& heat_pump = AddHeater(0x70, true);

	gas.Faults({ HeaterFaults::HighLimit });
	heat_pump.Faults({});
	Advance(AlertMonitor::HEATER_FAULT_DELAY_SECONDS + 10);
	BOOST_CHECK_EQUAL(rec.transitions.back().detail, "Heater (0x68): High limit");

	heat_pump.Faults({ HeaterFaults::Offline });
	Advance(AlertMonitor::HEATER_FAULT_DELAY_SECONDS + 10);
	BOOST_CHECK_EQUAL(rec.transitions.back().detail, "Heater (0x68): High limit; Heat pump (0x70): Offline");
	BOOST_CHECK_EQUAL(rec.CountFor(ConditionKeys::HeaterFault), 2u);

	gas.Faults({ HeaterFaults::FieldInterlock });
	Advance(10);
	BOOST_CHECK_EQUAL(rec.transitions.back().detail, "Heater (0x68): Field interlock; Heat pump (0x70): Offline");

	gas.Faults({});
	Advance(10);
	BOOST_CHECK_EQUAL(rec.transitions.back().detail, "Heat pump (0x70): Offline");
	BOOST_CHECK(rec.transitions.back().raised);
	BOOST_CHECK_EQUAL(rec.CountFor(ConditionKeys::HeaterFault), 4u);
}

BOOST_AUTO_TEST_SUITE_END()
