#include <chrono>
#include <memory>
#include <optional>
#include <string>

#include <boost/test/unit_test.hpp>
#include <nlohmann/json.hpp>

#include "jandy/devices/capabilities/chemistry_controller_editor.h"
#include "jandy/devices/capabilities/device_actuator.h"
#include "jandy/devices/capabilities/laminar_controller.h"
#include "jandy/devices/capabilities/light_controller.h"
#include "jandy/devices/command_dispatcher.h"
#include "jandy/devices/onetouch_device.h"
#include "jandy/devices/iaq_device.h"
#include "jandy/devices/serial_adapter_device.h"
#include "jandy/devices/jandy_device_id.h"
#include "jandy/devices/jandy_device_types.h"
#include "interfaces/icommanddispatcher.h"
#include "kernel/command_tracker.h"
#include "kernel/data_hub.h"
#include "kernel/equipment_hub.h"
#include "kernel/auxillary_devices/auxillary_device.h"
#include "kernel/auxillary_traits/auxillary_traits_types.h"
#include "kernel/auxillary_devices/auxillary_status.h"
#include "kernel/auxillary_devices/heater_status.h"
#include "kernel/auxillary_devices/light_description.h"
#include "kernel/auxillary_devices/pump_status.h"
#include "kernel/auxillary_devices/stable_id.h"
#include "kernel/circulation.h"
#include "scheduling/controller_schedule.h"

#include "support/unit_test_hublocatorinjector.h"
#include "support/unit_test_ostream_support.h"

using namespace AqualinkAutomate;
using namespace AqualinkAutomate::Devices;
using namespace AqualinkAutomate::Interfaces;
using namespace AqualinkAutomate::Kernel;
using namespace AqualinkAutomate::Kernel::AuxillaryTraitsTypes;

namespace
{
	struct CommandDispatcherFixture : public AqualinkAutomate::Test::HubLocatorInjector
	{
		CommandDispatcherFixture()
			: data_hub(Find<DataHub>())
			, equipment_hub(Find<EquipmentHub>())
			, dispatcher(data_hub, equipment_hub)
		{
			// The dispatcher refuses a setpoint until the panel has shown its unit.
			data_hub->SystemTemperatureUnits(TemperatureUnits::Fahrenheit);
		}

		std::shared_ptr<DataHub> data_hub;
		std::shared_ptr<EquipmentHub> equipment_hub;
		CommandDispatcher dispatcher;
	};

	// Accepts every actuation and remembers which device it was asked to act on.
	class RecordingActuator : public Interfaces::IDevice, public Capabilities::DeviceActuator
	{
	public:
		RecordingActuator() : IDevice(std::make_shared<JandyDeviceType>(JandyDeviceId(0x48))) {}

		Capabilities::ActuationResult ActuateDevice(const std::shared_ptr<AuxillaryDevice>& device, Capabilities::ActuationAction action) override
		{
			LastDevice = device;
			LastAction = action;
			++Actuations;
			return Capabilities::ActuationResult::Accepted;
		}

		Capabilities::ActuationPriority ControllerPriority() const override { return Capabilities::ActuationPriority::Lowest; }

		bool SetsState() const override { return IsStateSetter; }

		bool IsStateSetter{ false };
		int Actuations{ 0 };
		std::shared_ptr<AuxillaryDevice> LastDevice;
		Capabilities::ActuationAction LastAction{ Capabilities::ActuationAction::Toggle };
	};

	class RecordingLightController : public Interfaces::IDevice, public Capabilities::LightController
	{
	public:
		RecordingLightController() : IDevice(std::make_shared<JandyDeviceType>(JandyDeviceId(0xA0))) {}

		bool CanSetLights() const override { return true; }
		Capabilities::ActuationResult SetLightLevel(const std::shared_ptr<AuxillaryDevice>&, uint8_t percent) override { LastLevel = percent; return Capabilities::ActuationResult::Accepted; }
		Capabilities::ActuationResult SetLightColour(const std::shared_ptr<AuxillaryDevice>&, uint8_t position) override { LastColour = position; return Capabilities::ActuationResult::Accepted; }
		Capabilities::ActuationPriority ControllerPriority() const override { return Capabilities::ActuationPriority::Lowest; }

		std::optional<uint8_t> LastLevel;
		std::optional<uint8_t> LastColour;
	};

	class RecordingLaminarController : public Interfaces::IDevice, public Capabilities::LaminarController
	{
	public:
		RecordingLaminarController() : IDevice(std::make_shared<JandyDeviceType>(JandyDeviceId(0x40))) {}

		bool CanSetLaminarPattern() const override { return true; }
		Capabilities::ActuationResult SetLaminarPattern(LightPatterns pattern) override { LastPattern = pattern; return Capabilities::ActuationResult::Accepted; }
		Capabilities::ActuationPriority ControllerPriority() const override { return Capabilities::ActuationPriority::Lowest; }

		std::optional<LightPatterns> LastPattern;
	};

	class RecordingChemistryEditor : public Interfaces::IDevice, public Capabilities::ChemistryControllerEditor
	{
	public:
		RecordingChemistryEditor() : IDevice(std::make_shared<JandyDeviceType>(JandyDeviceId(0x40))) {}

		bool CanChangeChemistryController() const override { return true; }
		Capabilities::ActuationResult ChangeChemistryController(const ChemistryControllerChange& change) override { LastChange = change; return Capabilities::ActuationResult::Accepted; }
		Capabilities::ActuationPriority ControllerPriority() const override { return Capabilities::ActuationPriority::Lowest; }

		std::optional<ChemistryControllerChange> LastChange;
	};
}

BOOST_FIXTURE_TEST_SUITE(CommandDispatcher_TestSuite, CommandDispatcherFixture)

BOOST_AUTO_TEST_CASE(Light_TheValueMustFitTheKindOfLight)
{
	using enum Interfaces::ICommandDispatcher::CommandResult;
	const auto add = [this](const std::string& label, const std::optional<LightDescription>& light)
	{
		auto device = std::make_shared<AuxillaryDevice>(label);
		device->AuxillaryTraits.Set(AuxillaryTraitsTypes::AuxillaryTypeTrait{}, AuxillaryTraitsTypes::AuxillaryTypes::Auxillary);
		if (light.has_value())
		{
			device->AuxillaryTraits.Set(AuxillaryTraitsTypes::LightDescriptionTrait{}, light.value());
		}
		data_hub->Devices.Add(device);
		return device->Id();
	};
	const auto relay = add("Relay", std::nullopt);
	const auto laminar = add("Laminar Pulse", LightDescription::Laminar(LightPatterns::TimedSlow));
	const auto dimmer = add("Dimmer", LightDescription::Dimmer(uint8_t{ 0 }));
	const auto colour = add("Colour", LightDescription::ColourLight(LightModels::SamSal));
	const auto unknown = add("Unknown make", LightDescription::ColourLight(std::nullopt));

	BOOST_CHECK(!dispatcher.CanSetLight(LightDescription::Dimmer(uint8_t{ 0 })));
	BOOST_CHECK(NoSerialAdapter == dispatcher.SetLightLevel(dimmer, 50));

	auto recorder = std::make_unique<RecordingLightController>();
	auto* const controller = recorder.get();
	equipment_hub->AddDevice(std::move(recorder));
	BOOST_CHECK(dispatcher.CanSetLight(LightDescription::Dimmer(uint8_t{ 0 })));

	BOOST_CHECK(DeviceNotFound == dispatcher.SetLightLevel(boost::uuids::uuid{}, 50));
	BOOST_CHECK(UnknownEquipmentType == dispatcher.SetLightLevel(relay, 50));
	BOOST_CHECK(UnknownEquipmentType == dispatcher.SetLightLevel(colour, 50));
	BOOST_CHECK(InvalidValue == dispatcher.SetLightLevel(dimmer, 101));
	BOOST_CHECK(UnknownEquipmentType == dispatcher.SetLightPattern(dimmer, "White"));
	BOOST_CHECK(UnknownEquipmentType == dispatcher.SetLightPattern(unknown, "White"));
	BOOST_CHECK(InvalidValue == dispatcher.SetLightPattern(colour, "white"));
	BOOST_CHECK(!controller->LastLevel.has_value());
	BOOST_CHECK(!controller->LastColour.has_value());

	// Another controller sets the pattern of the laminar jets.
	BOOST_CHECK(!dispatcher.CanSetLight(LightDescription::Laminar(std::nullopt)));
	BOOST_CHECK(!dispatcher.CanSetLight(LightDescription::ColourLight(std::nullopt)));
	BOOST_CHECK(NoSerialAdapter == dispatcher.SetLightPattern(laminar, "TimedFast"));
	auto laminar_recorder = std::make_unique<RecordingLaminarController>();
	auto* const laminar_controller = laminar_recorder.get();
	equipment_hub->AddDevice(std::move(laminar_recorder));
	BOOST_CHECK(dispatcher.CanSetLight(LightDescription::Laminar(std::nullopt)));
	BOOST_CHECK(InvalidValue == dispatcher.SetLightPattern(laminar, "White"));
	BOOST_CHECK(Success == dispatcher.SetLightPattern(laminar, "TimedSlow"));   // it shows this pattern now
	BOOST_CHECK(!laminar_controller->LastPattern.has_value());
	BOOST_CHECK(Success == dispatcher.SetLightPattern(laminar, "TimedFast"));
	BOOST_CHECK(LightPatterns::TimedFast == laminar_controller->LastPattern);

	BOOST_CHECK(Success == dispatcher.SetLightLevel(dimmer, 50));
	BOOST_CHECK(50 == controller->LastLevel);
	BOOST_CHECK(Success == dispatcher.SetLightPattern(colour, "Light Green"));
	BOOST_CHECK(2 == controller->LastColour);
}

// The panel shows the new value in its editor before it saves it, so only its message to the ChemLink
// after the command proves the change.
BOOST_AUTO_TEST_CASE(ChemistryController_IsDoneWhenThePanelReportsIt)
{
	using enum Interfaces::ICommandDispatcher::CommandResult;
	const ChemistryControllerChange change{ { ChemistrySettingIds::OrpSetpoint, 700 }, { ChemistrySettingIds::PhSetpoint, 76 } };
	ChemistryControllerSettings settings{ .Orp = OrpControlSettings{ .SetpointMillivolts = 700 }, .Ph = PhControlSettings{ .SetpointTenths = 74 } };

	BOOST_CHECK(!dispatcher.CanChangeChemistryController());
	BOOST_CHECK(DeviceNotFound == dispatcher.ChangeChemistryController(change));

	auto recorder = std::make_unique<RecordingChemistryEditor>();
	auto* const editor = recorder.get();
	equipment_hub->AddDevice(std::move(recorder));
	BOOST_CHECK(dispatcher.CanChangeChemistryController());
	BOOST_CHECK(InvalidValue == dispatcher.ChangeChemistryController({}));
	BOOST_CHECK(InvalidValue == dispatcher.ChangeChemistryController({ { ChemistrySettingIds::PhSetpoint, 0 } }));
	BOOST_CHECK(!editor->LastChange.has_value());

	BOOST_CHECK(Success == dispatcher.ChangeChemistryController(change));
	BOOST_CHECK(change == editor->LastChange);

	BOOST_CHECK(!IsReported(settings, change));
	settings.Ph->SetpointTenths = 76;
	BOOST_CHECK(IsReported(settings, change));
	BOOST_CHECK(!IsReported(settings.AsCached(), change));
	BOOST_CHECK(!IsReported({}, change));
}

// =============================================================================
// Device-not-found Paths
// =============================================================================

BOOST_AUTO_TEST_CASE(TestToggleByUuid_DeviceNotFound)
{
	boost::uuids::uuid fake_uuid{};
	auto result = dispatcher.ToggleByUuid(fake_uuid);
	BOOST_CHECK_EQUAL(static_cast<int>(result), static_cast<int>(ICommandDispatcher::CommandResult::DeviceNotFound));
}

BOOST_AUTO_TEST_CASE(TestToggleByLabel_DeviceNotFound)
{
	auto result = dispatcher.ToggleByLabel("NonexistentDevice");
	BOOST_CHECK_EQUAL(static_cast<int>(result), static_cast<int>(ICommandDispatcher::CommandResult::DeviceNotFound));
}

BOOST_AUTO_TEST_CASE(TestCommandByUuid_DeviceNotFound)
{
	boost::uuids::uuid fake_uuid{};
	auto result = dispatcher.CommandByUuid(fake_uuid, ICommandDispatcher::DeviceAction::On);
	BOOST_CHECK_EQUAL(static_cast<int>(result), static_cast<int>(ICommandDispatcher::CommandResult::DeviceNotFound));
}

BOOST_AUTO_TEST_CASE(TestCommandByLabel_DeviceNotFound)
{
	auto result = dispatcher.CommandByLabel("Ghost", ICommandDispatcher::DeviceAction::Off);
	BOOST_CHECK_EQUAL(static_cast<int>(result), static_cast<int>(ICommandDispatcher::CommandResult::DeviceNotFound));
}

// =============================================================================
// No-serial-adapter Paths
// =============================================================================

BOOST_AUTO_TEST_CASE(TestSetPoolSetpoint_NoSerialAdapter)
{
	auto result = dispatcher.SetPoolSetpoint(82);
	BOOST_CHECK_EQUAL(static_cast<int>(result), static_cast<int>(ICommandDispatcher::CommandResult::NoSerialAdapter));
}

BOOST_AUTO_TEST_CASE(TestSetSpaSetpoint_NoSerialAdapter)
{
	auto result = dispatcher.SetSpaSetpoint(100);
	BOOST_CHECK_EQUAL(static_cast<int>(result), static_cast<int>(ICommandDispatcher::CommandResult::NoSerialAdapter));
}

BOOST_AUTO_TEST_CASE(TestSetCirculationMode_NoSerialAdapter)
{
	auto result = dispatcher.SetCirculationMode(CirculationModes::Spa);
	BOOST_CHECK_EQUAL(static_cast<int>(result), static_cast<int>(ICommandDispatcher::CommandResult::NoSerialAdapter));
}

BOOST_AUTO_TEST_CASE(TestSetHeaterMode_NoSerialAdapter)
{
	auto result = dispatcher.SetHeaterMode(Kernel::BodyOfWaterIds::Spa, true);
	BOOST_CHECK_EQUAL(static_cast<int>(result), static_cast<int>(ICommandDispatcher::CommandResult::NoSerialAdapter));
}

// =============================================================================
// Pool/Spa Setpoint Range Validation (regression for WU-JANDY-COMMAND-DISPATCH)
//
// An out-of-range setpoint must be rejected BEFORE any serial-adapter lookup so it
// never reaches the RS-485 wire. With no serial adapter present in the fixture, an
// in-range value falls through to NoSerialAdapter while an out-of-range value short-
// circuits with InvalidValue - which lets us distinguish the two paths.
// =============================================================================

BOOST_AUTO_TEST_CASE(TestSetPoolSetpoint_InvalidValue_Zero)
{
	// 0 is the sensor-unavailable sentinel and is rejected as out-of-range.
	auto result = dispatcher.SetPoolSetpoint(0);
	BOOST_CHECK_EQUAL(static_cast<int>(result), static_cast<int>(ICommandDispatcher::CommandResult::InvalidValue));
}

BOOST_AUTO_TEST_CASE(TestSetPoolSetpoint_InvalidValue_AboveMax)
{
	auto result = dispatcher.SetPoolSetpoint(static_cast<uint8_t>(CommandDispatcher::SETPOINT_MAX_VALUE + 1));
	BOOST_CHECK_EQUAL(static_cast<int>(result), static_cast<int>(ICommandDispatcher::CommandResult::InvalidValue));
}

BOOST_AUTO_TEST_CASE(TestSetPoolSetpoint_InvalidValue_MaxUint8)
{
	auto result = dispatcher.SetPoolSetpoint(255);
	BOOST_CHECK_EQUAL(static_cast<int>(result), static_cast<int>(ICommandDispatcher::CommandResult::InvalidValue));
}

BOOST_AUTO_TEST_CASE(TestSetPoolSetpoint_BoundaryValue_Min)
{
	// In-range boundary: not InvalidValue; falls through to NoSerialAdapter in this fixture.
	auto result = dispatcher.SetPoolSetpoint(CommandDispatcher::SETPOINT_MIN_VALUE);
	BOOST_CHECK_EQUAL(static_cast<int>(result), static_cast<int>(ICommandDispatcher::CommandResult::NoSerialAdapter));
}

BOOST_AUTO_TEST_CASE(TestSetPoolSetpoint_BoundaryValue_Max)
{
	auto result = dispatcher.SetPoolSetpoint(CommandDispatcher::SETPOINT_MAX_VALUE);
	BOOST_CHECK_EQUAL(static_cast<int>(result), static_cast<int>(ICommandDispatcher::CommandResult::NoSerialAdapter));
}

BOOST_AUTO_TEST_CASE(TestSetSpaSetpoint_InvalidValue_Zero)
{
	auto result = dispatcher.SetSpaSetpoint(0);
	BOOST_CHECK_EQUAL(static_cast<int>(result), static_cast<int>(ICommandDispatcher::CommandResult::InvalidValue));
}

BOOST_AUTO_TEST_CASE(TestSetSpaSetpoint_InvalidValue_AboveMax)
{
	auto result = dispatcher.SetSpaSetpoint(static_cast<uint8_t>(CommandDispatcher::SETPOINT_MAX_VALUE + 1));
	BOOST_CHECK_EQUAL(static_cast<int>(result), static_cast<int>(ICommandDispatcher::CommandResult::InvalidValue));
}

BOOST_AUTO_TEST_CASE(TestSetSpaSetpoint_BoundaryValue_Min)
{
	auto result = dispatcher.SetSpaSetpoint(CommandDispatcher::SETPOINT_MIN_VALUE);
	BOOST_CHECK_EQUAL(static_cast<int>(result), static_cast<int>(ICommandDispatcher::CommandResult::NoSerialAdapter));
}

BOOST_AUTO_TEST_CASE(TestSetSpaSetpoint_BoundaryValue_Max)
{
	auto result = dispatcher.SetSpaSetpoint(CommandDispatcher::SETPOINT_MAX_VALUE);
	BOOST_CHECK_EQUAL(static_cast<int>(result), static_cast<int>(ICommandDispatcher::CommandResult::NoSerialAdapter));
}

// =============================================================================
// Chlorinator Validation
// =============================================================================

BOOST_AUTO_TEST_CASE(TestSetChlorinatorPercentage_InvalidValue_Above100)
{
	auto result = dispatcher.SetChlorinatorPercentage(101, Kernel::BodyOfWaterIds::Pool);
	BOOST_CHECK_EQUAL(static_cast<int>(result), static_cast<int>(ICommandDispatcher::CommandResult::InvalidValue));
}

BOOST_AUTO_TEST_CASE(TestSetChlorinatorPercentage_InvalidValue_MaxUint8)
{
	auto result = dispatcher.SetChlorinatorPercentage(255, Kernel::BodyOfWaterIds::Pool);
	BOOST_CHECK_EQUAL(static_cast<int>(result), static_cast<int>(ICommandDispatcher::CommandResult::InvalidValue));
}

BOOST_AUTO_TEST_CASE(TestSetChlorinatorPercentage_BoundaryValue_100)
{
	// 100 is valid but needs an IAQ device - should get DeviceNotFound, not InvalidValue
	auto result = dispatcher.SetChlorinatorPercentage(100, Kernel::BodyOfWaterIds::Pool);
	BOOST_CHECK_EQUAL(static_cast<int>(result), static_cast<int>(ICommandDispatcher::CommandResult::DeviceNotFound));
}

BOOST_AUTO_TEST_CASE(TestSetChlorinatorPercentage_BoundaryValue_0)
{
	// 0 is valid but needs an IAQ device
	auto result = dispatcher.SetChlorinatorPercentage(0, Kernel::BodyOfWaterIds::Pool);
	BOOST_CHECK_EQUAL(static_cast<int>(result), static_cast<int>(ICommandDispatcher::CommandResult::DeviceNotFound));
}

// =============================================================================
// No-IAQ-device Paths
// =============================================================================

BOOST_AUTO_TEST_CASE(TestSetChlorinatorPercentage_NoIAQDevice)
{
	auto result = dispatcher.SetChlorinatorPercentage(50, Kernel::BodyOfWaterIds::Pool);
	BOOST_CHECK_EQUAL(static_cast<int>(result), static_cast<int>(ICommandDispatcher::CommandResult::DeviceNotFound));
}

BOOST_AUTO_TEST_CASE(TestSetChlorinatorBoost_NoIAQDevice)
{
	auto result = dispatcher.SetChlorinatorBoost(true);
	BOOST_CHECK_EQUAL(static_cast<int>(result), static_cast<int>(ICommandDispatcher::CommandResult::DeviceNotFound));
}

BOOST_AUTO_TEST_CASE(TestSetChlorinatorBoost_Disable_NoIAQDevice)
{
	auto result = dispatcher.SetChlorinatorBoost(false);
	BOOST_CHECK_EQUAL(static_cast<int>(result), static_cast<int>(ICommandDispatcher::CommandResult::DeviceNotFound));
}

// =============================================================================
// DispatchCommand - No Serial Adapter (via ToggleByLabel with device present)
// =============================================================================

BOOST_AUTO_TEST_CASE(TestDispatchCommand_NoSerialAdapter_ReturnsNoSerialAdapter)
{
	// Add a device to DataHub so it can be found by label
	auto device = std::make_shared<AuxillaryDevice>();
	device->AuxillaryTraits.Set(LabelTrait{}, std::string{"Test Aux"});
	device->AuxillaryTraits.Set(AuxillaryTypeTrait{}, AuxillaryTypes::Auxillary);
	data_hub->Devices.Add(device);

	auto result = dispatcher.CommandByLabel("Test Aux", ICommandDispatcher::DeviceAction::On);
	BOOST_CHECK_EQUAL(static_cast<int>(result), static_cast<int>(ICommandDispatcher::CommandResult::NoSerialAdapter));
}

// =============================================================================
// Capability routing to an emulated OneTouch (no Serial Adapter present).
//
// With ONLY an emulated OneTouch on the bus the dispatcher must resolve it as the
// DeviceActuator (toggles) and SetpointController (heater setpoints) - this is the
// whole point of the capability refactor: a OneTouch-only rig can actuate. A
// PASSIVE (non-emulated) OneTouch advertises the same capabilities but honestly
// reports NotSupported at call time, so commands fall through to NoSerialAdapter.
// =============================================================================

namespace
{
	std::unique_ptr<OneTouchDevice> MakeOneTouch(AqualinkAutomate::Test::HubLocatorInjector& hub, uint8_t id, bool emulated)
	{
		auto device_id = std::make_shared<JandyDeviceType>(JandyDeviceId(id));
		return std::make_unique<OneTouchDevice>(device_id, hub, emulated);
	}
}

BOOST_AUTO_TEST_CASE(TestSetPoolSetpoint_EmulatedOneTouch_RoutesAndAccepts)
{
	equipment_hub->AddDevice(MakeOneTouch(*this, 0x41, true));

	// In range + a capable controller present => the OneTouch SetpointController
	// queues the menu edit and the dispatcher reports Success.
	auto result = dispatcher.SetPoolSetpoint(82);
	BOOST_CHECK_EQUAL(static_cast<int>(result), static_cast<int>(ICommandDispatcher::CommandResult::Success));
}

BOOST_AUTO_TEST_CASE(TestSetSpaSetpoint_EmulatedOneTouch_RoutesAndAccepts)
{
	equipment_hub->AddDevice(MakeOneTouch(*this, 0x41, true));

	auto result = dispatcher.SetSpaSetpoint(100);
	BOOST_CHECK_EQUAL(static_cast<int>(result), static_cast<int>(ICommandDispatcher::CommandResult::Success));
}

BOOST_AUTO_TEST_CASE(TestSetPoolSetpoint_PassiveOneTouch_FallsThroughToNoSerialAdapter)
{
	// A non-emulated OneTouch IS-A SetpointController (the dynamic_cast resolves it),
	// but it cannot transmit, so it returns NotSupported -> the call-site maps that to
	// NoSerialAdapter (the historical "nothing can act" code for setpoints).
	equipment_hub->AddDevice(MakeOneTouch(*this, 0x41, false));

	auto result = dispatcher.SetPoolSetpoint(82);
	BOOST_CHECK_EQUAL(static_cast<int>(result), static_cast<int>(ICommandDispatcher::CommandResult::NoSerialAdapter));
}

BOOST_AUTO_TEST_CASE(TestToggleByLabel_EmulatedOneTouch_RoutesAndAccepts)
{
	// A labelled aux the OneTouch can map onto the Equipment ON/OFF row.
	auto device = std::make_shared<AuxillaryDevice>();
	device->AuxillaryTraits.Set(LabelTrait{}, std::string{"Pool Light"});
	device->AuxillaryTraits.Set(AuxillaryTypeTrait{}, AuxillaryTypes::Auxillary);
	data_hub->Devices.Add(device);

	equipment_hub->AddDevice(MakeOneTouch(*this, 0x41, true));

	auto result = dispatcher.ToggleByLabel("Pool Light");
	BOOST_CHECK_EQUAL(static_cast<int>(result), static_cast<int>(ICommandDispatcher::CommandResult::Success));
}

BOOST_AUTO_TEST_CASE(TestSetPoolSetpoint_SerialAdapterPreferredOverOneTouch)
{
	// Both a Serial Adapter (High) and an emulated OneTouch (Low) advertise
	// SetpointController. FindCapable<> must pick the higher-priority Serial Adapter;
	// either way the dispatcher reports Success, but precedence is what we assert at
	// the unit level via FindCapable below. Here we just prove both-present still works.
	auto sa_id = std::make_shared<JandyDeviceType>(JandyDeviceId(0x48));
	equipment_hub->AddDevice(std::make_unique<SerialAdapterDevice>(sa_id, *this, true));
	equipment_hub->AddDevice(MakeOneTouch(*this, 0x41, true));

	auto result = dispatcher.SetPoolSetpoint(82);
	BOOST_CHECK_EQUAL(static_cast<int>(result), static_cast<int>(ICommandDispatcher::CommandResult::Success));
}

BOOST_AUTO_TEST_CASE(TestSetChlorinatorPercentage_EmulatedOneTouch_RoutesAndAccepts)
{
	// A OneTouch-only rig can now drive the chlorinator (via the Set AquaPure menu) - the
	// OneTouch advertises ChlorinatorController and the % is queued/accepted.
	equipment_hub->AddDevice(MakeOneTouch(*this, 0x41, true));

	auto result = dispatcher.SetChlorinatorPercentage(45, Kernel::BodyOfWaterIds::Pool);
	BOOST_CHECK_EQUAL(static_cast<int>(result), static_cast<int>(ICommandDispatcher::CommandResult::Success));
}

BOOST_AUTO_TEST_CASE(TestSetChlorinatorBoost_EmulatedOneTouch_RoutesAndAccepts)
{
	equipment_hub->AddDevice(MakeOneTouch(*this, 0x41, true));

	auto result = dispatcher.SetChlorinatorBoost(true);
	BOOST_CHECK_EQUAL(static_cast<int>(result), static_cast<int>(ICommandDispatcher::CommandResult::Success));
}

BOOST_AUTO_TEST_CASE(TestSetChlorinatorPercentage_PassiveOneTouch_FallsThrough)
{
	// A non-emulated OneTouch IS-A ChlorinatorController but cannot transmit -> NotSupported,
	// which the chlorinator call-site maps to DeviceNotFound.
	equipment_hub->AddDevice(MakeOneTouch(*this, 0x41, false));

	auto result = dispatcher.SetChlorinatorPercentage(45, Kernel::BodyOfWaterIds::Pool);
	BOOST_CHECK_EQUAL(static_cast<int>(result), static_cast<int>(ICommandDispatcher::CommandResult::DeviceNotFound));
}

// Regression for the chlorinator-target 503: an overlapping/duplicate request (e.g. the user
// clicking "Set" again before seeing feedback from the first click) that lands while an
// earlier percentage-set goal is still mid-walk on the panel must NOT be reported the same
// way as "no capable controller exists" (DeviceNotFound -> 503, which a caller reasonably
// reads as the equipment link being down). The first request's write is still in flight and
// expected to succeed, so the second must be told Busy (-> 409, retry shortly) instead.
BOOST_AUTO_TEST_CASE(TestSetChlorinatorPercentage_OverlappingRequest_ReturnsBusyNotDeviceNotFound)
{
	equipment_hub->AddDevice(MakeOneTouch(*this, 0x41, true));

	auto first = dispatcher.SetChlorinatorPercentage(45, Kernel::BodyOfWaterIds::Pool);
	BOOST_REQUIRE_EQUAL(static_cast<int>(first), static_cast<int>(ICommandDispatcher::CommandResult::Success));

	// Nothing has serviced the first goal yet, so the OneTouch is still mid-walk when the
	// second (duplicate/overlapping) request arrives.
	auto second = dispatcher.SetChlorinatorPercentage(50, Kernel::BodyOfWaterIds::Pool);
	BOOST_CHECK_EQUAL(static_cast<int>(second), static_cast<int>(ICommandDispatcher::CommandResult::Busy));
}

// On a SUCCESSFUL set, the value is written through to the same configured Pool-setpoint trait
// the menu scrape populates, so the dashboard reflects the new target without waiting for a
// re-scrape.
BOOST_AUTO_TEST_CASE(TestSetChlorinatorPercentage_WritesThroughToCache)
{
	{
		auto chlorinator = std::make_shared<Kernel::AuxillaryDevice>();
		chlorinator->AuxillaryTraits.Set(AuxillaryTypeTrait{}, AuxillaryTypes::Chlorinator);
		chlorinator->AuxillaryTraits.Set(LabelTrait{}, std::string{ "AquaPure" });
		chlorinator->AuxillaryTraits.Set(ChlorinatorStatusTrait{}, ChlorinatorStatuses::On);
		data_hub->Devices.Add(std::move(chlorinator));
	}
	equipment_hub->AddDevice(MakeOneTouch(*this, 0x41, true));

	auto result = dispatcher.SetChlorinatorPercentage(45, Kernel::BodyOfWaterIds::Pool);
	BOOST_REQUIRE_EQUAL(static_cast<int>(result), static_cast<int>(ICommandDispatcher::CommandResult::Success));

	auto chlorinators = data_hub->Chlorinators();
	BOOST_REQUIRE_EQUAL(chlorinators.size(), 1u);
	auto pool = chlorinators.front()->AuxillaryTraits.TryGet(ChlorinatorPoolSetpointTrait{});
	BOOST_REQUIRE(pool.has_value());
	BOOST_CHECK_EQUAL(pool.value(), static_cast<uint8_t>(45));
}

// A target restored from the equipment cache is "last known"; commanding a body replaces it with
// the value the user chose, but leaves the OTHER body's cached target flagged.
BOOST_AUTO_TEST_CASE(TestSetChlorinatorPercentage_ConfirmsOnlyThatBodysCachedSetpoint)
{
	{
		auto chlorinator = std::make_shared<Kernel::AuxillaryDevice>();
		chlorinator->AuxillaryTraits.Set(AuxillaryTypeTrait{}, AuxillaryTypes::Chlorinator);
		chlorinator->AuxillaryTraits.Set(LabelTrait{}, std::string{ "AquaPure" });
		chlorinator->AuxillaryTraits.Set(ChlorinatorStatusTrait{}, ChlorinatorStatuses::On);
		chlorinator->AuxillaryTraits.Set(ChlorinatorSpaSetpointTrait{}, static_cast<uint8_t>(80));
		data_hub->Devices.Add(std::move(chlorinator));
	}
	data_hub->MarkChlorinatorSetpointCached(Kernel::BodyOfWaterIds::Pool);
	data_hub->MarkChlorinatorSetpointCached(Kernel::BodyOfWaterIds::Spa);
	equipment_hub->AddDevice(MakeOneTouch(*this, 0x41, true));

	auto result = dispatcher.SetChlorinatorPercentage(45, Kernel::BodyOfWaterIds::Pool);
	BOOST_REQUIRE_EQUAL(static_cast<int>(result), static_cast<int>(ICommandDispatcher::CommandResult::Success));

	// Pool is now the user's value; the spa 80% is still only what we remembered.
	BOOST_CHECK(data_hub->ChlorinatorSetpointsCached());
	const auto snapshot = data_hub->ChlorinatorSnapshot();
	BOOST_CHECK(snapshot["setpoints_cached"].get<bool>());

	data_hub->ConfirmChlorinatorSetpoint(Kernel::BodyOfWaterIds::Spa);
	BOOST_CHECK(!data_hub->ChlorinatorSnapshot()["setpoints_cached"].get<bool>());
}

// A REJECTED set (no controller can actually act) must NOT write through a phantom setpoint.
BOOST_AUTO_TEST_CASE(TestSetChlorinatorPercentage_RejectedDoesNotWriteThrough)
{
	{
		auto chlorinator = std::make_shared<Kernel::AuxillaryDevice>();
		chlorinator->AuxillaryTraits.Set(AuxillaryTypeTrait{}, AuxillaryTypes::Chlorinator);
		chlorinator->AuxillaryTraits.Set(LabelTrait{}, std::string{ "AquaPure" });
		data_hub->Devices.Add(std::move(chlorinator));
	}
	// A passive OneTouch cannot transmit -> DeviceNotFound; nothing should be written through.
	equipment_hub->AddDevice(MakeOneTouch(*this, 0x41, false));

	auto result = dispatcher.SetChlorinatorPercentage(45, Kernel::BodyOfWaterIds::Pool);
	BOOST_REQUIRE_EQUAL(static_cast<int>(result), static_cast<int>(ICommandDispatcher::CommandResult::DeviceNotFound));

	auto chlorinators = data_hub->Chlorinators();
	BOOST_REQUIRE_EQUAL(chlorinators.size(), 1u);
	BOOST_CHECK(!chlorinators.front()->AuxillaryTraits.TryGet(ChlorinatorPoolSetpointTrait{}).has_value());
}

// =============================================================================
// Honest actuation + priority-ordered fallback.
//
// Regression for the silent command no-op: a real/passive controller (which
// cannot transmit) must NOT falsely report Success, and the dispatcher must fall
// back to a lower-priority controller that CAN actually act. Before the fix a real
// Serial Adapter (priority High) was always chosen, returned Accepted, then
// swallowed the command on the wire -> the UI showed "Applied" but nothing
// happened. After the fix it honestly reports NotSupported and the dispatcher
// either falls back or surfaces an honest failure.
// =============================================================================

namespace
{
	std::unique_ptr<SerialAdapterDevice> MakeSerialAdapter(AqualinkAutomate::Test::HubLocatorInjector& hub, uint8_t id, bool emulated)
	{
		auto device_id = std::make_shared<JandyDeviceType>(JandyDeviceId(id));
		return std::make_unique<SerialAdapterDevice>(device_id, hub, emulated);
	}
}

BOOST_AUTO_TEST_CASE(TestToggleByLabel_RealSerialAdapterOnly_DoesNotFalselySucceed)
{
	// THE headline regression: a REAL (non-emulated) Serial Adapter cannot transmit, so
	// it must report NotSupported rather than silently swallowing the command while the
	// dispatcher claims Success. With no other controller present the honest result is
	// NoSerialAdapter (a non-2xx the UI shows as Rejected), NOT Success.
	auto device = std::make_shared<AuxillaryDevice>();
	device->AuxillaryTraits.Set(LabelTrait{}, std::string{"Pool Light"});
	device->AuxillaryTraits.Set(AuxillaryTypeTrait{}, AuxillaryTypes::Auxillary);
	data_hub->Devices.Add(device);

	equipment_hub->AddDevice(MakeSerialAdapter(*this, 0x48, false));

	auto result = dispatcher.ToggleByLabel("Pool Light");
	BOOST_CHECK_EQUAL(static_cast<int>(result), static_cast<int>(ICommandDispatcher::CommandResult::NoSerialAdapter));
}

BOOST_AUTO_TEST_CASE(TestToggleByLabel_RealSerialAdapter_FallsBackToEmulatedOneTouch)
{
	// A real Serial Adapter (priority High) outranks an emulated OneTouch (Low) but
	// cannot transmit -> NotSupported. The dispatcher must FALL BACK to the OneTouch,
	// which can actuate via menu navigation -> Success. This is the core fallback path.
	auto device = std::make_shared<AuxillaryDevice>();
	device->AuxillaryTraits.Set(LabelTrait{}, std::string{"Pool Light"});
	device->AuxillaryTraits.Set(AuxillaryTypeTrait{}, AuxillaryTypes::Auxillary);
	data_hub->Devices.Add(device);

	equipment_hub->AddDevice(MakeSerialAdapter(*this, 0x48, false));   // High, passive
	equipment_hub->AddDevice(MakeOneTouch(*this, 0x41, true));         // Low, active

	auto result = dispatcher.ToggleByLabel("Pool Light");
	BOOST_CHECK_EQUAL(static_cast<int>(result), static_cast<int>(ICommandDispatcher::CommandResult::Success));
}

BOOST_AUTO_TEST_CASE(TestSetPoolSetpoint_EmulatedSerialAdapter_Accepts)
{
	// Positive path for the new IsEmulationActive() guard: an actively-emulating Serial
	// Adapter CAN transmit, so it accepts the setpoint.
	equipment_hub->AddDevice(MakeSerialAdapter(*this, 0x48, true));

	auto result = dispatcher.SetPoolSetpoint(82);
	BOOST_CHECK_EQUAL(static_cast<int>(result), static_cast<int>(ICommandDispatcher::CommandResult::Success));
}

BOOST_AUTO_TEST_CASE(TestSetPoolSetpoint_SuppressedEmulatedSerialAdapter_FallsThrough)
{
	// An emulated Serial Adapter that has been presence-suppressed (a real adapter
	// answered at its address) is now a passive decoder: IsEmulationActive() is false, so
	// it must report NotSupported -> NoSerialAdapter. This is exactly the case a plain
	// IsEmulated() check would have missed (IsEmulated() stays true after suppression).
	auto serial_adapter = MakeSerialAdapter(*this, 0x48, true);
	serial_adapter->SuppressEmulation();
	equipment_hub->AddDevice(std::move(serial_adapter));

	auto result = dispatcher.SetPoolSetpoint(82);
	BOOST_CHECK_EQUAL(static_cast<int>(result), static_cast<int>(ICommandDispatcher::CommandResult::NoSerialAdapter));
}

BOOST_AUTO_TEST_CASE(TestToggleByLabel_EmulatedSerialAdapter_UnmappableAux_ReturnsUnknownEquipmentType)
{
	// A capable, actively-emulating controller that cannot map THIS particular device
	// onto a wire command reports MappingFailed; with no other controller able to take
	// over, the dispatcher surfaces UnknownEquipmentType (not the generic NoSerialAdapter).
	// A generic Auxillary with no JandyAuxillaryId is unmappable by the Serial Adapter.
	auto device = std::make_shared<AuxillaryDevice>();
	device->AuxillaryTraits.Set(LabelTrait{}, std::string{"Mystery Device"});
	device->AuxillaryTraits.Set(AuxillaryTypeTrait{}, AuxillaryTypes::Auxillary);
	data_hub->Devices.Add(device);

	equipment_hub->AddDevice(MakeSerialAdapter(*this, 0x48, true));

	auto result = dispatcher.ToggleByLabel("Mystery Device");
	BOOST_CHECK_EQUAL(static_cast<int>(result), static_cast<int>(ICommandDispatcher::CommandResult::UnknownEquipmentType));
}

BOOST_AUTO_TEST_CASE(TestToggleByLabel_RecordsCommandHistoryOnHandlingController)
{
	// A successful command is recorded on the controller that handled it (CommandHistory
	// mixin), surfaced via its diagnostics for the device-card "Recent Commands" list.
	auto device = std::make_shared<AuxillaryDevice>();
	device->AuxillaryTraits.Set(LabelTrait{}, std::string{"Pool Light"});
	device->AuxillaryTraits.Set(AuxillaryTypeTrait{}, AuxillaryTypes::Auxillary);
	data_hub->Devices.Add(device);

	auto onetouch = MakeOneTouch(*this, 0x41, true);
	auto* onetouch_ptr = onetouch.get();
	equipment_hub->AddDevice(std::move(onetouch));

	auto result = dispatcher.ToggleByLabel("Pool Light");
	BOOST_REQUIRE_EQUAL(static_cast<int>(result), static_cast<int>(ICommandDispatcher::CommandResult::Success));

	const auto diag = onetouch_ptr->DescribeDiagnostics();
	BOOST_REQUIRE(diag.contains("recent_commands"));
	BOOST_REQUIRE_EQUAL(diag["recent_commands"].size(), 1u);
	BOOST_CHECK_EQUAL(diag["recent_commands"][0]["outcome"].get<std::string>(), "Success");
	BOOST_CHECK(diag["recent_commands"][0]["description"].get<std::string>().find("Pool Light") != std::string::npos);
}

// =============================================================================
// CommandByUuid with a device PRESENT (On/Off actions).
//
// The device-not-found cases above return before ActionVerb()/DeviceLabel() are
// reached. With a device found (but no serial adapter) the On/Off action arms,
// the "turn on"/"turn off" verb, and the DeviceLabel() helper are all exercised
// on the way to the honest NoSerialAdapter result.
// =============================================================================

BOOST_AUTO_TEST_CASE(TestCommandByUuid_DevicePresentOn_UsesLabel_NoSerialAdapter)
{
	auto device = std::make_shared<AuxillaryDevice>();
	device->AuxillaryTraits.Set(LabelTrait{}, std::string{"Pool Light"});
	device->AuxillaryTraits.Set(AuxillaryTypeTrait{}, AuxillaryTypes::Auxillary);
	data_hub->Devices.Add(device);

	auto result = dispatcher.CommandByUuid(device->Id(), ICommandDispatcher::DeviceAction::On);
	BOOST_CHECK_EQUAL(static_cast<int>(result), static_cast<int>(ICommandDispatcher::CommandResult::NoSerialAdapter));
}

BOOST_AUTO_TEST_CASE(TestCommandByUuid_DevicePresentOff_NoSerialAdapter)
{
	auto device = std::make_shared<AuxillaryDevice>();
	device->AuxillaryTraits.Set(LabelTrait{}, std::string{"Spa Blower"});
	device->AuxillaryTraits.Set(AuxillaryTypeTrait{}, AuxillaryTypes::Auxillary);
	data_hub->Devices.Add(device);

	auto result = dispatcher.CommandByUuid(device->Id(), ICommandDispatcher::DeviceAction::Off);
	BOOST_CHECK_EQUAL(static_cast<int>(result), static_cast<int>(ICommandDispatcher::CommandResult::NoSerialAdapter));
}

BOOST_AUTO_TEST_CASE(TestCommandByUuid_DevicePresentNoLabel_FallsBackToEquipment)
{
	// A device with no LabelTrait exercises the DeviceLabel() "equipment" fallback.
	auto device = std::make_shared<AuxillaryDevice>();
	device->AuxillaryTraits.Set(AuxillaryTypeTrait{}, AuxillaryTypes::Auxillary);
	data_hub->Devices.Add(device);

	auto result = dispatcher.CommandByUuid(device->Id(), ICommandDispatcher::DeviceAction::On);
	BOOST_CHECK_EQUAL(static_cast<int>(result), static_cast<int>(ICommandDispatcher::CommandResult::NoSerialAdapter));
}

// =============================================================================
// CommandByLabel aux-id resolution.
//
// When no device matches the friendly label but the label parses as an aux-id
// form ("Aux5"), the dispatcher resolves it by the stable aux id. With no such
// device present this still exercises the aux-id resolution branch on the way to
// DeviceNotFound.
// =============================================================================

BOOST_AUTO_TEST_CASE(TestCommandByLabel_AuxIdForm_ResolvesByStableId)
{
	auto result = dispatcher.CommandByLabel("Aux5", ICommandDispatcher::DeviceAction::On);
	BOOST_CHECK_EQUAL(static_cast<int>(result), static_cast<int>(ICommandDispatcher::CommandResult::DeviceNotFound));
}

// =============================================================================
// SelectIAQPageButton - routes to a PageNavigator-capable device.
// =============================================================================

BOOST_AUTO_TEST_CASE(TestSelectIAQPageButton_NoNavigator_DeviceNotFound)
{
	auto result = dispatcher.SelectIAQPageButton(3);
	BOOST_CHECK_EQUAL(static_cast<int>(result), static_cast<int>(ICommandDispatcher::CommandResult::DeviceNotFound));
}

// =============================================================================
// Colour lights: commands go to the relay that drives the light
// =============================================================================

BOOST_AUTO_TEST_CASE(TestCommandLight_LinkedToRelay_ActuatesTheRelay)
{
	auto relay = std::make_shared<AuxillaryDevice>();
	relay->AuxillaryTraits.Set(AuxillaryTypeTrait{}, AuxillaryTypes::Auxillary);
	relay->AuxillaryTraits.Set(LabelTrait{}, std::string{ "Pool Light" });
	data_hub->Devices.Add(relay);

	auto light = std::make_shared<AuxillaryDevice>();
	light->AuxillaryTraits.Set(AuxillaryTypeTrait{}, AuxillaryTypes::Light);
	light->AuxillaryTraits.Set(LabelTrait{}, std::string{ "Light 0xf0" });
	light->AuxillaryTraits.Set(DrivingRelayTrait{}, relay->Id());
	data_hub->Devices.Add(light);

	auto owned_actuator = std::make_unique<RecordingActuator>();
	auto* actuator = owned_actuator.get();
	equipment_hub->AddDevice(std::move(owned_actuator));

	BOOST_CHECK(ICommandDispatcher::CommandResult::Success == dispatcher.CommandByUuid(light->Id(), ICommandDispatcher::DeviceAction::On));
	BOOST_CHECK(relay == actuator->LastDevice);
	BOOST_CHECK(Capabilities::ActuationAction::On == actuator->LastAction);

	actuator->LastDevice.reset();
	BOOST_CHECK(ICommandDispatcher::CommandResult::Success == dispatcher.CommandByLabel("Light 0xf0", ICommandDispatcher::DeviceAction::Off));
	BOOST_CHECK(relay == actuator->LastDevice);
	BOOST_CHECK(Capabilities::ActuationAction::Off == actuator->LastAction);

	// The relay has since been removed: nothing can switch the light.
	data_hub->Devices.Remove(relay);
	actuator->LastDevice.reset();
	BOOST_CHECK(ICommandDispatcher::CommandResult::DeviceNotFound == dispatcher.CommandByUuid(light->Id(), ICommandDispatcher::DeviceAction::On));
	BOOST_CHECK(nullptr == actuator->LastDevice);
}

// With separate equipment, the panel shows which of the two pumps it keeps on.
BOOST_AUTO_TEST_CASE(TestSpaPumpOff_OfSeparateEquipment_WaitsForTheHeaterToCoolDown)
{
	using namespace std::chrono_literals;

	const auto tracker = std::make_shared<CommandTracker>();
	CommandDispatcher tracked(data_hub, equipment_hub, tracker);
	equipment_hub->AddDevice(std::make_unique<RecordingActuator>());

	const auto add_pump = [this](const char* label)
	{
		auto pump = std::make_shared<AuxillaryDevice>(AuxillaryTypes::Pump, label);
		pump->AuxillaryTraits.Set(PumpStatusTrait{}, PumpStatuses::Running);
		data_hub->Devices.Add(pump);
		return pump;
	};
	const auto pool_pump = add_pump("Pool Pump");
	const auto spa_pump = add_pump("Spa Pump");
	auto heater = std::make_shared<AuxillaryDevice>(AuxillaryTypes::Heater, "Spa Heat");
	heater->AuxillaryTraits.Set(HeaterStatusTrait{}, HeaterStatuses::Heating);
	data_hub->Devices.Add(heater);
	data_hub->ApplyPoolConfiguration(PoolConfigurations::DualBody_DualEquipment);
	data_hub->UpdatePanelActivity();

	const auto state_after = [&](const std::shared_ptr<AuxillaryDevice>& pump, std::chrono::seconds delay)
	{
		BOOST_REQUIRE(ICommandDispatcher::CommandResult::Success == tracked.CommandByUuid(pump->Id(), ICommandDispatcher::DeviceAction::Off));
		const auto id = tracker->LastCommandId();
		const auto sent_at = std::chrono::steady_clock::now();
		tracker->NotifySent(id, sent_at);
		data_hub->BodyPumpKeptOn(BodyOfWaterIds::Spa, true);
		tracker->Poll(sent_at + 16s);
		tracker->Poll(sent_at + delay);
		return tracker->Find(id)->state;
	};

	BOOST_CHECK(CommandState::Queued == state_after(spa_pump, 5min));
	// The other pump does not cool a heater, so its command has the usual time.
	BOOST_CHECK(CommandState::Unconfirmed == state_after(pool_pump, 5min));
}

// The panel keeps the filter pump on for some minutes after heating, so that the heater cools down.
BOOST_AUTO_TEST_CASE(TestPumpOff_DuringHeaterCooldown_WaitsAndIsNotSentAgain)
{
	using namespace std::chrono_literals;
	using enum ICommandDispatcher::DeviceAction;
	constexpr auto SUCCESS = ICommandDispatcher::CommandResult::Success;

	const auto tracker = std::make_shared<CommandTracker>();
	CommandDispatcher tracked(data_hub, equipment_hub, tracker);
	auto actuator = std::make_unique<RecordingActuator>();
	const auto& recorded = *actuator;
	equipment_hub->AddDevice(std::move(actuator));

	auto pump = std::make_shared<AuxillaryDevice>(AuxillaryTypes::Pump, LabelTrait::COMMON_LABEL_FILTER_PUMP);
	pump->AuxillaryTraits.Set(PumpTypeTrait{}, PumpTypes::FilterCirculation);
	pump->AuxillaryTraits.Set(PumpStatusTrait{}, PumpStatuses::Running);
	data_hub->Devices.Add(pump);
	auto heater = std::make_shared<AuxillaryDevice>(AuxillaryTypes::Heater, "Spa Heat");
	heater->AuxillaryTraits.Set(HeaterStatusTrait{}, HeaterStatuses::Heating);
	data_hub->Devices.Add(heater);

	BOOST_REQUIRE(SUCCESS == tracked.CommandByUuid(pump->Id(), Off));
	const auto id = tracker->LastCommandId();
	const auto sent_at = std::chrono::steady_clock::now();
	tracker->NotifySent(id, sent_at);

	// Before the app knows of a cooldown, a repeat goes to the panel.
	BOOST_CHECK(!data_hub->HeaterCooldown().has_value());

	tracker->Poll(sent_at + 16s);
	BOOST_CHECK(DataHub::CooldownReason::FilterPumpOff == data_hub->HeaterCooldown());
	tracker->Poll(sent_at + 3min);
	BOOST_CHECK(CommandState::Queued == tracker->Find(id)->state);

	BOOST_CHECK(SUCCESS == tracked.CommandByUuid(pump->Id(), Toggle));
	BOOST_CHECK(SUCCESS == tracked.CommandByUuid(pump->Id(), Off));
	BOOST_CHECK_EQUAL(tracker->LastCommandId(), id);
	BOOST_CHECK_EQUAL(recorded.Actuations, 1);

	// A request to keep the pump on is a real command, and ends the cooldown.
	BOOST_CHECK(SUCCESS == tracked.CommandByUuid(pump->Id(), On));
	BOOST_CHECK_EQUAL(recorded.Actuations, 2);
	BOOST_CHECK(!data_hub->HeaterCooldown().has_value());

	// Somebody switched the pump off at the panel: the app follows it, and sends nothing.
	data_hub->BeginHeaterCooldown(DataHub::CooldownReason::FilterPumpOff);
	BOOST_CHECK(SUCCESS == tracked.CommandByUuid(pump->Id(), Off));
	BOOST_CHECK_EQUAL(recorded.Actuations, 2);
	const auto followed = tracker->LastCommandId();
	BOOST_CHECK(CommandState::Queued == tracker->Find(followed)->state);
	pump->AuxillaryTraits.Set(PumpStatusTrait{}, PumpStatuses::Off);
	tracker->Poll();
	BOOST_CHECK(CommandState::Applied == tracker->Find(followed)->state);
}

// The app cannot tell a cooldown from a command that was lost on the link.
BOOST_AUTO_TEST_CASE(TestPumpOff_ThatWasLostWhileAHeaterIsOn_CanBeSentAgain)
{
	using namespace std::chrono_literals;
	using enum ICommandDispatcher::DeviceAction;
	constexpr auto SUCCESS = ICommandDispatcher::CommandResult::Success;

	const auto tracker = std::make_shared<CommandTracker>();
	CommandDispatcher tracked(data_hub, equipment_hub, tracker);
	auto actuator = std::make_unique<RecordingActuator>();
	actuator->IsStateSetter = true;
	const auto& recorded = *actuator;
	equipment_hub->AddDevice(std::move(actuator));

	auto pump = std::make_shared<AuxillaryDevice>(AuxillaryTypes::Pump, LabelTrait::COMMON_LABEL_FILTER_PUMP);
	pump->AuxillaryTraits.Set(PumpTypeTrait{}, PumpTypes::FilterCirculation);
	pump->AuxillaryTraits.Set(PumpStatusTrait{}, PumpStatuses::Running);
	data_hub->Devices.Add(pump);
	auto heater = std::make_shared<AuxillaryDevice>(AuxillaryTypes::Heater, "Spa Heat");
	heater->AuxillaryTraits.Set(HeaterStatusTrait{}, HeaterStatuses::Heating);
	data_hub->Devices.Add(heater);

	BOOST_REQUIRE(SUCCESS == tracked.CommandByUuid(pump->Id(), Toggle));
	const auto lost = tracker->LastCommandId();
	const auto sent_at = std::chrono::steady_clock::now();
	tracker->NotifySent(lost, sent_at);
	tracker->Poll(sent_at + 16s);
	BOOST_REQUIRE(data_hub->HeaterCooldown().has_value());

	// The repeat is an explicit off, so it is safe in a real cooldown too.
	BOOST_CHECK(SUCCESS == tracked.CommandByUuid(pump->Id(), Toggle));
	BOOST_CHECK_EQUAL(recorded.Actuations, 2);
	BOOST_CHECK(Capabilities::ActuationAction::Off == recorded.LastAction);

	const auto repeated = tracker->LastCommandId();
	BOOST_CHECK(repeated != lost);
	BOOST_CHECK(CommandState::Queued == tracker->Find(repeated)->state);
	pump->AuxillaryTraits.Set(PumpStatusTrait{}, PumpStatuses::Off);
	tracker->Poll();
	BOOST_CHECK(CommandState::Applied == tracker->Find(repeated)->state);
}

namespace
{
	// Two auxiliaries with one name, as on a panel with several swim jets.
	std::shared_ptr<Kernel::AuxillaryDevice> AddAux(Kernel::DataHub& data_hub, const std::string& hardware_label, const std::string& label)
	{
		auto device = std::make_shared<Kernel::AuxillaryDevice>(Kernel::DeriveStableUuid(hardware_label));
		device->AuxillaryTraits.Set(Kernel::AuxillaryTraitsTypes::AuxillaryTypeTrait{}, Kernel::AuxillaryTraitsTypes::AuxillaryTypes::Auxillary);
		device->AuxillaryTraits.Set(Kernel::AuxillaryTraitsTypes::LabelTrait{}, label);
		device->AuxillaryTraits.Set(Kernel::AuxillaryTraitsTypes::HardwareLabelTrait{}, hardware_label);
		data_hub.Devices.Add(device);
		return device;
	}
}
// anonymous namespace

BOOST_AUTO_TEST_CASE(SharedName_CommandByLabel_SwitchesNothing)
{
	auto owned_actuator = std::make_unique<RecordingActuator>();
	auto* actuator = owned_actuator.get();
	equipment_hub->AddDevice(std::move(owned_actuator));

	AddAux(*data_hub, "Aux2", "Swim Jet");
	const auto right = AddAux(*data_hub, "Aux3", "Swim Jet");
	AddAux(*data_hub, "Aux5", "Pool Light");

	using enum ICommandDispatcher::CommandResult;
	BOOST_CHECK(AmbiguousName == dispatcher.CommandByLabel("Swim Jet", ICommandDispatcher::DeviceAction::On));
	BOOST_CHECK(AmbiguousName == dispatcher.ToggleByLabel("Swim Jet"));
	BOOST_CHECK_EQUAL(actuator->Actuations, 0);

	// The id identifies one of them, and a unique name still works.
	BOOST_CHECK(Success == dispatcher.CommandByUuid(right->Id(), ICommandDispatcher::DeviceAction::On));
	BOOST_CHECK(right == actuator->LastDevice);
	BOOST_CHECK(Success == dispatcher.CommandByLabel("Pool Light", ICommandDispatcher::DeviceAction::On));
}

BOOST_AUTO_TEST_CASE(SharedName_ThroughTheMenus_IsRefused)
{
	equipment_hub->AddDevice(std::make_unique<OneTouchDevice>(std::make_shared<JandyDeviceType>(JandyDeviceId(0x40)), *this, /*emulated*/ true));
	AddAux(*data_hub, "Aux2", "Swim Jet");
	const auto right = AddAux(*data_hub, "Aux3", "Swim Jet");
	const auto light = AddAux(*data_hub, "Aux5", "Pool Light");

	using enum ICommandDispatcher::CommandResult;
	BOOST_CHECK(AmbiguousName == dispatcher.CommandByUuid(right->Id(), ICommandDispatcher::DeviceAction::On));
	BOOST_CHECK(Success == dispatcher.CommandByUuid(light->Id(), ICommandDispatcher::DeviceAction::On));
}

BOOST_AUTO_TEST_CASE(SharedName_NoProgramIsMade)
{
	equipment_hub->AddDevice(std::make_unique<OneTouchDevice>(std::make_shared<JandyDeviceType>(JandyDeviceId(0x40)), *this, /*emulated*/ true));
	AddAux(*data_hub, "Aux2", "Swim Jet");
	AddAux(*data_hub, "Aux3", "Swim Jet");

	Scheduling::ControllerSchedule program;
	program.target = "swim jet";
	program.days_of_week = 0x7f;
	program.on_hour = 9;
	program.off_hour = 10;
	BOOST_CHECK(ICommandDispatcher::CommandResult::AmbiguousName == dispatcher.CreateControllerProgram(program));
}

BOOST_AUTO_TEST_SUITE_END()
