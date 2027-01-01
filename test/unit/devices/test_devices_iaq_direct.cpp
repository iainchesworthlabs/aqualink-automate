#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include <boost/signals2.hpp>
#include <boost/test/unit_test.hpp>

#include "jandy/auxillaries/jandy_auxillary_id.h"
#include "jandy/auxillaries/jandy_auxillary_traits_types.h"
#include "jandy/devices/iaq_direct_device.h"
#include "jandy/devices/jandy_device_id.h"
#include "jandy/devices/jandy_device_types.h"
#include "jandy/devices/serial_adapter_device.h"
#include "jandy/messages/iaq/iaq_message_control_data_response.h"
#include "jandy/messages/jandy_message_ack.h"
#include "kernel/auxillary_devices/auxillary_device.h"
#include "kernel/command_tracker.h"
#include "kernel/data_hub.h"
#include "kernel/equipment_hub.h"
#include "kernel/temperature.h"

#include "support/unit_test_mockreplayharness.h"
#include "support/unit_test_protocolmessagebuilder.h"

using namespace AqualinkAutomate;
using namespace AqualinkAutomate::Devices;
using Capabilities::ActuationResult;

namespace
{
	constexpr uint8_t ADDRESS{ 0xA0 };
	constexpr uint8_t PAGE_HALF{ 0x30 };
	constexpr uint8_t PROBE{ 0x00 };
	constexpr uint8_t HEARTBEAT{ 0x53 };
	constexpr uint8_t COMMAND_READY{ 0x73 };
	constexpr uint8_t MAIN_STATUS{ 0x70 };
	constexpr uint8_t AUX_STATUS{ 0x72 };
	constexpr uint8_t REPORT{ 0x60 };

	using Bytes = std::vector<uint8_t>;

	// A real module fills its long answers with zeros to 17 bytes.
	Bytes Filled(Bytes contents)
	{
		contents.resize(17);
		return contents;
	}

	struct DirectPanelFixture
	{
		explicit DirectPanelFixture(DirectPanelFeatures features = {}) :
			device(std::make_shared<JandyDeviceType>(JandyDeviceId(ADDRESS)), harness.HubLocatorRef(), features),
			acks(Messages::JandyMessage_Ack::GetPublisher()->connect([this](std::reference_wrapper<const Messages::JandyMessage_Ack> message) { Record(message.get()); })),
			long_messages(Messages::IAQMessage_ControlDataResponse::GetPublisher()->connect([this](std::reference_wrapper<const Messages::IAQMessage_ControlDataResponse> message) { Record(message.get()); }))
		{
			harness.DataHub()->SystemTemperatureUnits(Kernel::TemperatureUnits::Celsius);
		}

		template<typename MESSAGE>
		void Record(const MESSAGE& message)
		{
			reply.clear();
			message.SerializeContents(reply);
		}

		// Send one message to the device, and get the contents of its reply.
		Bytes Send(uint8_t command, const Bytes& payload = {}, uint8_t address = ADDRESS)
		{
			reply.clear();
			harness.Replay(Test::MessageBuilder::CreateValidChecksummedMessage(address, command, payload));
			return reply;
		}

		void Connect()
		{
			for (int i = 0; i < 3; ++i) { Send(HEARTBEAT); }
		}

		Test::MockReplayHarness harness;
		IAQDirectDevice device;
		Bytes reply;
		boost::signals2::scoped_connection acks;
		boost::signals2::scoped_connection long_messages;
	};
}

BOOST_FIXTURE_TEST_SUITE(IAQDirectDevice_TestSuite, DirectPanelFixture)

// The replies of the real module on a REV T panel (powercycle_1.cap).
BOOST_AUTO_TEST_CASE(StartUp_GetsTheRepliesOfARealModule)
{
	BOOST_CHECK((Bytes{ 0x00, 0x00 } == Send(PROBE)));
	BOOST_CHECK((Bytes{ 0x61, 0x00 } == Send(0x61, { 0x00, 0x00, 0x00, 0x01, 0x00, 0x1D })));
	BOOST_CHECK((Bytes{ 0x50, 0x00 } == Send(0x50, { 0x20, 0x20, 0x20, 0x20, 0x20, 0x20, 0x20, 0x20, 0x20, 0x00 })));
	BOOST_CHECK((Bytes{ 0x51, 0x00 } == Send(0x51, { '1', 'B', 'A', '6', '2', '8', '2', '5', 'B', '7', 'C', '6', '9', 'A', '4', 'C', 0x00 })));
	BOOST_CHECK((Bytes{ 0x59, 0x00 } == Send(0x59, { 0x01 })));
	BOOST_CHECK((Bytes{ 0x52, 0x00 } == Send(0x52, { 0x03 })));
	BOOST_CHECK((Bytes{ 0x1F, 0x00 } == Send(HEARTBEAT)));

	BOOST_CHECK((Filled({ 0x55 }) == Send(0x55)));
	BOOST_CHECK((Filled({ 0x58 }) == Send(0x58)));
}

BOOST_AUTO_TEST_CASE(NoCommand_BeforeThePanelKeepsContact)
{
	BOOST_CHECK(ActuationResult::NotSupported == device.SetPoolSetpoint(28));
	Connect();
	BOOST_CHECK(ActuationResult::Accepted == device.SetPoolSetpoint(28));
	BOOST_CHECK(ActuationResult::Busy == device.SetPoolSetpoint(29));
	BOOST_CHECK(ActuationResult::NotSupported == device.SetCirculationMode(Kernel::CirculationModes::Spa));
}

// The values that the training emulator accepted.
BOOST_AUTO_TEST_CASE(BothSetPoints_GoInOneMessage)
{
	Connect();
	BOOST_REQUIRE(ActuationResult::Accepted == device.SetPoolSetpoint(28));
	Send(HEARTBEAT);
	BOOST_REQUIRE(ActuationResult::Accepted == device.SetSpaSetpoint(38));

	const auto sent = Send(COMMAND_READY);
	BOOST_CHECK((Filled({ 0x73, 0x02, 0x05, 0x06, 0x00, 28, 0x00, 38 }) == sent));
	BOOST_CHECK(ActuationResult::Busy == device.SetSpaSetpoint(39));

	Send(HEARTBEAT);
	harness.DataHub()->PoolTempSetpoint(Kernel::Temperature::ConvertToTemperatureInCelsius(28));
	Send(HEARTBEAT);
	BOOST_CHECK(ActuationResult::Busy == device.SetSpaSetpoint(39));   // the spa set point is not reported yet
	harness.DataHub()->SpaTempSetpoint(Kernel::Temperature::ConvertToTemperatureInCelsius(38));
	Send(HEARTBEAT);
	BOOST_CHECK(ActuationResult::Accepted == device.SetSpaSetpoint(39));
	BOOST_CHECK(!device.IsRefusedByPanel());
}

BOOST_AUTO_TEST_CASE(SetPoint_IsSentInOneMessage_AndConfirmed)
{
	Connect();
	BOOST_REQUIRE(ActuationResult::Accepted == device.SetSpaSetpoint(38));
	const auto tracker = std::make_shared<Kernel::CommandTracker>();
	const auto id = tracker->Track({ .description = "set the spa setpoint to 38", .evidence = [](auto) { return false; }, .evidence_only_after_sent = true });
	device.RecordTrackedCommand("set the spa setpoint to 38", "Success", tracker, id);

	BOOST_CHECK((Bytes{ 0x3F, 0x20 } == Send(HEARTBEAT)));

	BOOST_CHECK((Filled({ 0x73, 0x01, 0x06, 0x00, 38 }) == Send(COMMAND_READY)));

	// It asks for the status, and the panel reports the new value.
	BOOST_CHECK((Bytes{ 0x1F, 0x08 } == Send(HEARTBEAT)));
	harness.DataHub()->SpaTempSetpoint(Kernel::Temperature::ConvertToTemperatureInCelsius(38));
	BOOST_CHECK(Kernel::CommandState::Queued == tracker->Find(id)->state);
	Send(HEARTBEAT);

	// The report comes sooner than the tracker accepts one as evidence.
	BOOST_CHECK(Kernel::CommandState::Applied == tracker->Find(id)->state);
	BOOST_CHECK(!device.IsRefusedByPanel());
	BOOST_CHECK(ActuationResult::Accepted == device.SetPoolSetpoint(28));
	Send(HEARTBEAT);
	BOOST_CHECK_EQUAL(Send(COMMAND_READY).at(2), 0x05);
}

BOOST_AUTO_TEST_CASE(ACommandThatThePanelIgnores_GoesToTheNextController)
{
	auto owned = std::make_unique<SerialAdapterDevice>(std::make_shared<JandyDeviceType>(JandyDeviceId(0x48)), harness.HubLocatorRef(), true);
	const auto* adapter = owned.get();
	harness.HubLocatorRef().Find<Kernel::EquipmentHub>()->AddDevice(std::move(owned));

	Connect();
	BOOST_REQUIRE(ActuationResult::Accepted == device.SetPoolSetpoint(28));
	Send(HEARTBEAT);
	Send(COMMAND_READY);
	BOOST_CHECK(!adapter->DescribeDiagnostics()["has_pending_command"].get<bool>());

	for (int i = 0; i < 10; ++i) { Send(HEARTBEAT); }

	BOOST_CHECK(device.IsRefusedByPanel());
	BOOST_CHECK(adapter->DescribeDiagnostics()["has_pending_command"].get<bool>());
	BOOST_CHECK(ActuationResult::NotSupported == device.SetPoolSetpoint(28));
}

// A panel with one body of water uses the same two numbers for other set points.
BOOST_AUTO_TEST_CASE(OneBodyOfWater_TheSetPointsHaveOtherNumbers)
{
	using Kernel::PanelSetPoint;
	harness.DataHub()->PoolConfiguration = Kernel::PoolConfigurations::SingleBody;
	harness.DataHub()->PoolTempSetpoint(Kernel::Temperature::ConvertToTemperatureInCelsius(28));
	harness.DataHub()->PoolTempSetpoint2(Kernel::Temperature::ConvertToTemperatureInCelsius(20));
	Connect();

	BOOST_CHECK(ActuationResult::NotSupported == device.ChangePanelSetPoint(PanelSetPoint::SecondPool, 21));   // the option is off
	harness.DataHub()->PanelFeatures.set_point_editing = Kernel::FeatureSwitch::On;
	BOOST_CHECK(ActuationResult::NotSupported == device.ChangePanelSetPoint(PanelSetPoint::FreezeProtection, 4));
	BOOST_CHECK(ActuationResult::MappingFailed == device.SetSpaSetpoint(38));
	BOOST_CHECK(ActuationResult::NotSupported == device.SetPoolSetpoint(20));   // not higher than the second one

	BOOST_REQUIRE(ActuationResult::Accepted == device.SetPoolSetpoint(29));
	Send(HEARTBEAT);
	BOOST_REQUIRE(ActuationResult::Accepted == device.ChangePanelSetPoint(PanelSetPoint::SecondPool, 21));
	BOOST_CHECK((Filled({ 0x73, 0x02, 0x06, 0x05, 0x00, 29, 0x00, 21 }) == Send(COMMAND_READY)));

	Send(HEARTBEAT);
	harness.DataHub()->PoolTempSetpoint(Kernel::Temperature::ConvertToTemperatureInCelsius(29));
	Send(HEARTBEAT);
	BOOST_CHECK(ActuationResult::Busy == device.SetPoolSetpoint(30));
	harness.DataHub()->PoolTempSetpoint2(Kernel::Temperature::ConvertToTemperatureInCelsius(21));
	Send(HEARTBEAT);
	BOOST_CHECK(ActuationResult::Accepted == device.SetPoolSetpoint(30));
}

BOOST_AUTO_TEST_CASE(ALimitOnReplies_CancelsTheCommand)
{
	Connect();
	BOOST_REQUIRE(ActuationResult::Accepted == device.SetPoolSetpoint(28));
	Send(HEARTBEAT);

	device.LimitReplies(Capabilities::ReplyLimit::EmptyOnly);
	BOOST_CHECK((Bytes{ 0x73, 0x00 } == Send(COMMAND_READY)));
	BOOST_CHECK(ActuationResult::NotSupported == device.SetPoolSetpoint(28));

	device.LimitReplies(Capabilities::ReplyLimit::Silent);
	BOOST_CHECK(Send(HEARTBEAT).empty());
	BOOST_CHECK(Send(0x58).empty());
}

BOOST_AUTO_TEST_SUITE_END()

namespace
{
	const Bytes ASK_FOR_TURN{ 0x3F, 0x20 };
	const Bytes ASK_FOR_MAIN_STATUS{ 0x1F, 0x08 };
	const Bytes ASK_FOR_AUX_STATUS{ 0x1F, 0x18 };
	const Bytes ASK_FOR_NOTHING{ 0x1F, 0x00 };

	struct SwitchingFixture : public DirectPanelFixture
	{
		SwitchingFixture() :
			DirectPanelFixture({ .setpoints = false, .switching = true })
		{
			harness.DataHub()->PoolConfiguration = Kernel::PoolConfigurations::DualBody_SharedEquipment;
			Connect();
		}

		// The panel's answer to a request for the status, and to a command.
		void ShowMain(bool pump, bool spa = false, uint8_t pool_heater = 0x00)
		{
			Send(MAIN_STATUS, { 0x05, 0x00, 0x01, 0x02, 0x03, 0x04, static_cast<uint8_t>(pump), pool_heater, static_cast<uint8_t>(spa), 0x00, 0x00 }, PAGE_HALF);
		}

		void ShowAux1(bool on, uint8_t kind = 0x00)
		{
			Send(AUX_STATUS, { 0x01, 0x01, static_cast<uint8_t>(on), 0x01, kind, 0x00, 0x04, 'A', 'u', 'x', '1' }, PAGE_HALF);
		}

		// Do the refresh that comes before the first on/off command.
		void Refresh()
		{
			BOOST_REQUIRE(ASK_FOR_TURN == Send(HEARTBEAT));
			BOOST_REQUIRE((Filled({ 0x73, 0x01, 0x41, 0x00 }) == Send(COMMAND_READY)));
			ShowMain(false);
		}

		ActuationResult SwitchAux1(Capabilities::ActuationAction action)
		{
			auto aux = std::make_shared<Kernel::AuxillaryDevice>();
			aux->AuxillaryTraits.Set(Auxillaries::JandyAuxillaryId{}, Auxillaries::JandyAuxillaryIds::Aux_1);
			return device.ActuateDevice(aux, action);
		}
	};

	// Aux 1 is a dimmer, and Aux 2 is a SAm/SAL colour light.
	struct LightsFixture : public DirectPanelFixture
	{
		LightsFixture() :
			DirectPanelFixture({ .setpoints = false, .lights = true })
		{
			Connect();
		}

		static std::shared_ptr<Kernel::AuxillaryDevice> Aux(Auxillaries::JandyAuxillaryIds id)
		{
			auto aux = std::make_shared<Kernel::AuxillaryDevice>();
			aux->AuxillaryTraits.Set(Auxillaries::JandyAuxillaryId{}, id);
			return aux;
		}

		// The panel reports a dimmer as on or off, with its last level.
		void ShowDimmer(bool on, uint8_t level) { Show(0x01, on, 0x01, 0x01, level); }
		void ShowColourLight(bool on) { Show(0x02, on, 0x07, 0x02, 0x02); }

		void Show(uint8_t aux, bool on, uint8_t type, uint8_t kind, uint8_t value)
		{
			Send(AUX_STATUS, { 0x01, aux, static_cast<uint8_t>(on), type, kind, value, 0x04, 'A', 'u', 'x', '1' }, PAGE_HALF);
		}

		const std::shared_ptr<Kernel::AuxillaryDevice> dimmer{ Aux(Auxillaries::JandyAuxillaryIds::Aux_1) };
		const std::shared_ptr<Kernel::AuxillaryDevice> colour_light{ Aux(Auxillaries::JandyAuxillaryIds::Aux_2) };
	};

	const Bytes ALL_CHANGES{ Filled({ 0x58, 0xFF, 0xFF, 0xFF, 0xFF, 0x07 }) };

	struct NoticesFixture : public DirectPanelFixture
	{
		NoticesFixture() :
			DirectPanelFixture({ .setpoints = false, .change_notices = true })
		{
		}
	};
}

BOOST_FIXTURE_TEST_SUITE(IAQDirectDevice_Switching_TestSuite, SwitchingFixture)

BOOST_AUTO_TEST_CASE(OnOffCommand_ReadsTheStateFirst_AndIsSentOnce)
{
	BOOST_REQUIRE(ActuationResult::Accepted == SwitchAux1(Capabilities::ActuationAction::On));
	BOOST_CHECK(ActuationResult::Busy == SwitchAux1(Capabilities::ActuationAction::Off));
	Refresh();

	BOOST_CHECK(ASK_FOR_AUX_STATUS == Send(HEARTBEAT));
	ShowMain(false);   // it does not show the auxiliary
	BOOST_CHECK(ASK_FOR_NOTHING == Send(HEARTBEAT));
	ShowAux1(false);

	BOOST_CHECK(ASK_FOR_TURN == Send(HEARTBEAT));
	const auto sent = Send(COMMAND_READY);
	BOOST_CHECK((Filled({ 0x73, 0x01, 0x21, 0x00 }) == sent));

	// The controller asks again, but the command must not go twice.
	BOOST_CHECK((Bytes{ COMMAND_READY, 0x00 } == Send(COMMAND_READY)));

	ShowAux1(true);
	Send(HEARTBEAT);
	Send(HEARTBEAT);
	BOOST_CHECK(!device.IsRefusedByPanel());

	// The panel does these commands, so the next one needs no refresh.
	BOOST_REQUIRE(ActuationResult::Accepted == SwitchAux1(Capabilities::ActuationAction::Off));
	BOOST_CHECK(ASK_FOR_AUX_STATUS == Send(HEARTBEAT));
}

// The panel can send the status without a refresh, so that alone does not show that it took one.
BOOST_AUTO_TEST_CASE(ARefreshThatThePanelDoesNotTake_StopsTheCommand)
{
	BOOST_REQUIRE(ActuationResult::Accepted == SwitchAux1(Capabilities::ActuationAction::On));
	Refresh();
	BOOST_CHECK((Bytes{ COMMAND_READY, 0x00 } == Send(COMMAND_READY)));
	BOOST_CHECK(device.IsRefusedByPanel());
	BOOST_CHECK(ASK_FOR_NOTHING == Send(HEARTBEAT));
}

// The status can go to a different iAqualink.
BOOST_AUTO_TEST_CASE(OnOffCommand_ReadsTheStateFromAnyIAqualink)
{
	BOOST_REQUIRE(ActuationResult::Accepted == SwitchAux1(Capabilities::ActuationAction::On));
	Refresh();
	BOOST_CHECK(ASK_FOR_AUX_STATUS == Send(HEARTBEAT));
	Send(AUX_STATUS, { 0x01, 0x01, 0x00, 0x01, 0x00, 0x00, 0x04, 'A', 'u', 'x', '1' }, 0x33);
	BOOST_CHECK(ASK_FOR_TURN == Send(HEARTBEAT));
}

BOOST_AUTO_TEST_CASE(EquipmentInTheCorrectState_GetsNoCommand)
{
	BOOST_REQUIRE(ActuationResult::Accepted == device.SetCirculationMode(Kernel::CirculationModes::Spa));
	Refresh();
	BOOST_CHECK(ASK_FOR_MAIN_STATUS == Send(HEARTBEAT));
	ShowMain(true, true);
	BOOST_CHECK(ASK_FOR_NOTHING == Send(HEARTBEAT));
	BOOST_CHECK(ActuationResult::Accepted == device.SetCirculationMode(Kernel::CirculationModes::Pool));
}

// The switch for spa mode is known only from panels that share one set of equipment.
BOOST_AUTO_TEST_CASE(SeparateEquipment_LeavesSpaModeToTheOtherControllers)
{
	harness.DataHub()->ApplyPoolConfiguration(Kernel::PoolConfigurations::DualBody_DualEquipment);
	BOOST_CHECK(ActuationResult::MappingFailed == device.SetCirculationMode(Kernel::CirculationModes::Spa));
}

BOOST_AUTO_TEST_CASE(AChangeBeforeTheTurn_CancelsTheCommand)
{
	BOOST_REQUIRE(ActuationResult::Accepted == device.SetHeaterMode(Kernel::BodyOfWaterIds::Pool, true));
	Refresh();
	Send(HEARTBEAT);
	ShowMain(true);
	BOOST_CHECK(ASK_FOR_TURN == Send(HEARTBEAT));

	// Somebody turns the heater on at the panel.
	ShowMain(true, false, 0x03);
	BOOST_CHECK((Bytes{ COMMAND_READY, 0x00 } == Send(COMMAND_READY)));
	BOOST_CHECK(ASK_FOR_NOTHING == Send(HEARTBEAT));
}

BOOST_AUTO_TEST_CASE(APanelThatIgnoresTheRefresh_GetsNoOnOffCommand)
{
	BOOST_REQUIRE(ActuationResult::Accepted == SwitchAux1(Capabilities::ActuationAction::On));
	Send(HEARTBEAT);
	Send(COMMAND_READY);
	for (int i = 0; i < 10; ++i)
	{
		BOOST_CHECK(ASK_FOR_NOTHING == Send(HEARTBEAT));
	}
	BOOST_CHECK(device.IsRefusedByPanel());
	BOOST_CHECK(ActuationResult::NotSupported == SwitchAux1(Capabilities::ActuationAction::On));
}

BOOST_AUTO_TEST_CASE(ACommandWithNoReport_IsNotSentAgain)
{
	BOOST_REQUIRE(ActuationResult::Accepted == SwitchAux1(Capabilities::ActuationAction::On));
	Refresh();
	Send(HEARTBEAT);
	ShowAux1(false);
	Send(HEARTBEAT);
	Send(COMMAND_READY);
	for (int i = 0; i < 12; ++i)
	{
		ShowAux1(false);
		BOOST_CHECK(ASK_FOR_TURN != Send(HEARTBEAT));
	}
	BOOST_CHECK(device.IsRefusedByPanel());
}

BOOST_AUTO_TEST_CASE(PumpOffDuringAHeaterCooldown_KeepsTheRoute)
{
	const auto switch_pump_off = [this](bool heater_is_on)
	{
		const auto heater = std::make_shared<Kernel::AuxillaryDevice>(Kernel::AuxillaryTraitsTypes::AuxillaryTypes::Heater, "Spa Heat");
		heater->AuxillaryTraits.Set(Kernel::AuxillaryTraitsTypes::HeaterStatusTrait{}, heater_is_on ? Kernel::HeaterStatuses::Heating : Kernel::HeaterStatuses::Off);
		const auto pump = std::make_shared<Kernel::AuxillaryDevice>(Kernel::AuxillaryTraitsTypes::AuxillaryTypes::Pump, "Filter Pump");
		pump->AuxillaryTraits.Set(Kernel::AuxillaryTraitsTypes::PumpTypeTrait{}, Kernel::PumpTypes::FilterCirculation);
		pump->AuxillaryTraits.Set(Kernel::AuxillaryTraitsTypes::PumpStatusTrait{}, Kernel::PumpStatuses::Running);
		harness.DataHub()->Devices.Add(heater);
		harness.DataHub()->Devices.Add(pump);

		BOOST_REQUIRE(ActuationResult::Accepted == device.ActuateDevice(pump, Capabilities::ActuationAction::Off));
		Refresh();
		Send(HEARTBEAT);
		ShowMain(true);
		Send(HEARTBEAT);
		Send(COMMAND_READY);
		for (int i = 0; i < 12; ++i)
		{
			BOOST_CHECK(ASK_FOR_TURN != Send(HEARTBEAT));
		}
	};

	switch_pump_off(true);
	BOOST_CHECK(!device.IsRefusedByPanel());
	BOOST_CHECK(harness.DataHub()->HeaterCooldown().has_value());
}

BOOST_AUTO_TEST_CASE(EquipmentThatIsNotARelay_IsNotSwitched)
{
	BOOST_REQUIRE(ActuationResult::Accepted == SwitchAux1(Capabilities::ActuationAction::On));
	Refresh();
	Send(HEARTBEAT);
	ShowAux1(false, 0x01);   // a dimmer
	BOOST_CHECK(ASK_FOR_NOTHING == Send(HEARTBEAT));
	BOOST_CHECK(!device.IsRefusedByPanel());

	// Now the type is known, so the next command goes to a different controller.
	BOOST_CHECK(ActuationResult::NotSupported == SwitchAux1(Capabilities::ActuationAction::On));
}

BOOST_AUTO_TEST_CASE(HeatersOfOtherPanelTypes_AndUnknownStates_AreRefused)
{
	BOOST_CHECK(ActuationResult::MappingFailed == SwitchAux1(Capabilities::ActuationAction::Toggle));   // the state is not known
	BOOST_CHECK(ActuationResult::NotSupported == device.SetCirculationMode(Kernel::CirculationModes::Spillover));
	BOOST_CHECK(ActuationResult::NotSupported == device.SetPoolSetpoint(28));

	harness.DataHub()->PoolConfiguration = Kernel::PoolConfigurations::SingleBody;
	BOOST_CHECK(ActuationResult::MappingFailed == device.SetHeaterMode(Kernel::BodyOfWaterIds::Pool, true));
}

BOOST_AUTO_TEST_SUITE_END()

// The bytes that a T.0.1 panel program took in the emulator.
BOOST_FIXTURE_TEST_SUITE(IAQDirectDevice_Lights_TestSuite, LightsFixture)

BOOST_AUTO_TEST_CASE(TheLevelOfADimmer_IsSentAndConfirmed)
{
	BOOST_REQUIRE(ActuationResult::Accepted == device.SetLightLevel(dimmer, 30));
	BOOST_CHECK(ActuationResult::Busy == device.SetLightLevel(dimmer, 40));

	BOOST_CHECK(ASK_FOR_AUX_STATUS == Send(HEARTBEAT));
	ShowDimmer(true, 75);
	BOOST_CHECK(ASK_FOR_TURN == Send(HEARTBEAT));
	BOOST_CHECK((Filled({ 0x73, 0x01, 0x21, 30 }) == Send(COMMAND_READY)));

	BOOST_CHECK(ASK_FOR_AUX_STATUS == Send(HEARTBEAT));
	ShowDimmer(true, 30);
	Send(HEARTBEAT);
	BOOST_CHECK(ASK_FOR_NOTHING == Send(HEARTBEAT));
	BOOST_CHECK(ActuationResult::Accepted == device.SetLightLevel(dimmer, 0));
}

BOOST_AUTO_TEST_CASE(AColour_IsSentAsItsPosition_AndTheLightCanGoOffFirst)
{
	BOOST_REQUIRE(ActuationResult::Accepted == device.SetLightColour(colour_light, 5));
	Send(HEARTBEAT);
	ShowColourLight(true);   // it is on, but the app does not know the colour, so the command goes
	Send(HEARTBEAT);
	BOOST_CHECK((Filled({ 0x73, 0x01, 0x22, 5 }) == Send(COMMAND_READY)));

	for (int i = 0; i < 12; ++i)
	{
		BOOST_CHECK(ASK_FOR_AUX_STATUS == Send(HEARTBEAT));
		ShowColourLight(false);
	}
	ShowColourLight(true);
	Send(HEARTBEAT);
	BOOST_CHECK(ASK_FOR_NOTHING == Send(HEARTBEAT));
	BOOST_CHECK(!device.IsRefusedByPanel());
}

// For a relay, the same command changes the state.
BOOST_AUTO_TEST_CASE(ARelay_GetsNoLevel)
{
	BOOST_REQUIRE(ActuationResult::Accepted == device.SetLightLevel(dimmer, 30));
	Send(HEARTBEAT);
	Show(0x01, true, 0x01, 0x00, 0x00);
	BOOST_CHECK(ASK_FOR_NOTHING == Send(HEARTBEAT));

	BOOST_REQUIRE(ActuationResult::Accepted == device.SetLightColour(dimmer, 3));
	Send(HEARTBEAT);
	ShowDimmer(true, 50);
	BOOST_CHECK(ASK_FOR_NOTHING == Send(HEARTBEAT));
}

BOOST_AUTO_TEST_CASE(ALightThatHasTheValue_GetsNoCommand)
{
	BOOST_REQUIRE(ActuationResult::Accepted == device.SetLightLevel(dimmer, 0));
	Send(HEARTBEAT);
	ShowDimmer(false, 75);
	BOOST_CHECK(ASK_FOR_NOTHING == Send(HEARTBEAT));
}

BOOST_AUTO_TEST_CASE(NoReport_LeavesTheRouteOpen)
{
	BOOST_REQUIRE(ActuationResult::Accepted == device.SetLightLevel(dimmer, 30));
	Send(HEARTBEAT);
	ShowDimmer(true, 75);
	Send(HEARTBEAT);
	Send(COMMAND_READY);
	for (int i = 0; i < 30; ++i)
	{
		BOOST_CHECK(ASK_FOR_TURN != Send(HEARTBEAT));
	}
	BOOST_CHECK(device.CanSetLights());
	BOOST_CHECK(ActuationResult::Accepted == device.SetLightLevel(dimmer, 30));
}

BOOST_AUTO_TEST_CASE(OffForALight_IsTheValueZero)
{
	ShowColourLight(true);
	BOOST_REQUIRE(ActuationResult::Accepted == device.ActuateDevice(colour_light, Capabilities::ActuationAction::Off));
	Send(HEARTBEAT);
	ShowColourLight(true);
	Send(HEARTBEAT);
	BOOST_CHECK((Filled({ 0x73, 0x01, 0x22, 0 }) == Send(COMMAND_READY)));

	// To switch it on needs a colour, so a different controller does that.
	BOOST_CHECK(ActuationResult::NotSupported == device.ActuateDevice(dimmer, Capabilities::ActuationAction::On));
}

BOOST_AUTO_TEST_CASE(IncorrectValues_AreRefused)
{
	BOOST_CHECK(ActuationResult::InvalidValue == device.SetLightLevel(dimmer, 101));
	BOOST_CHECK(ActuationResult::MappingFailed == device.SetLightLevel(Aux(Auxillaries::JandyAuxillaryIds::ExtraAux), 50));
	BOOST_CHECK(ActuationResult::MappingFailed == device.SetLightLevel(nullptr, 50));
	device.LimitFeatures({ .setpoints = false, .lights = false });
	BOOST_CHECK(!device.CanSetLights());
	BOOST_CHECK(ActuationResult::NotSupported == device.SetLightLevel(dimmer, 50));
}

BOOST_AUTO_TEST_SUITE_END()

BOOST_FIXTURE_TEST_SUITE(IAQDirectDevice_ChangeNotices_TestSuite, NoticesFixture)

BOOST_AUTO_TEST_CASE(ItAsksForNoticesOnce_AndReadsTheStatusAfterEach)
{
	Connect();
	BOOST_CHECK((Bytes{ 0x1F, 0x02 } == Send(HEARTBEAT)));
	BOOST_CHECK(ALL_CHANGES == Send(0x58));
	BOOST_CHECK(ASK_FOR_NOTHING == Send(HEARTBEAT));

	// From the training emulator: Aux 1 came on.
	BOOST_CHECK((Bytes{ REPORT, 0x00 } == Send(REPORT, { 0x02, 0x02, 0x01, 0x30, 0x01, 0x0B, 0x01, 0x12, 0x0D, 0x02, 0x00 }, PAGE_HALF)));
	BOOST_CHECK(ASK_FOR_MAIN_STATUS == Send(HEARTBEAT));
	BOOST_CHECK(ASK_FOR_AUX_STATUS == Send(HEARTBEAT));
	BOOST_CHECK(ASK_FOR_NOTHING == Send(HEARTBEAT));
}

// A real iAqualink appeared: the panel must not keep our list, which it can also use for the real one.
BOOST_AUTO_TEST_CASE(NoticesThatAreTurnedOff_AreCancelledAtThePanel)
{
	Connect();
	Send(HEARTBEAT);
	BOOST_REQUIRE(ALL_CHANGES == Send(0x58));

	device.LimitFeatures({ .setpoints = true });
	BOOST_CHECK((Bytes{ 0x1F, 0x02 } == Send(HEARTBEAT)));
	BOOST_CHECK(Filled({ 0x58 }) == Send(0x58));
	BOOST_CHECK(ASK_FOR_NOTHING == Send(HEARTBEAT));
	BOOST_CHECK(ActuationResult::Accepted == device.SetPoolSetpoint(28));
}

// Recorded on a REV T panel: the notice for the pool light (Aux 5) went to the real iAqualink.
BOOST_AUTO_TEST_CASE(ANoticeToAnotherIAqualink_IsUsed_ButNotAnswered)
{
	Connect();
	Send(HEARTBEAT);
	Send(0x58);
	BOOST_CHECK(ASK_FOR_NOTHING == Send(HEARTBEAT));

	BOOST_CHECK(Send(REPORT, { 0x02, 0x02, 0x05, 0x30, 0x01, 0x1A, 0x0C, 0x1B, 0x14, 0x2D, 0x00 }, 0x33).empty());
	BOOST_CHECK(ASK_FOR_MAIN_STATUS == Send(HEARTBEAT));
	BOOST_CHECK(ASK_FOR_AUX_STATUS == Send(HEARTBEAT));
	BOOST_CHECK(ASK_FOR_NOTHING == Send(HEARTBEAT));
}

// On the real panel, ten questions without an answer in time made the panel stop contact.
BOOST_AUTO_TEST_CASE(ARepeatedQuestion_GetsAShortAnswer_AndIsNotAskedForAgain)
{
	Connect();
	Send(HEARTBEAT);
	for (int i = 0; i < 4; ++i) { BOOST_CHECK(ALL_CHANGES == Send(0x58)); }
	BOOST_CHECK((Bytes{ 0x58, 0x00 } == Send(0x58)));
	BOOST_CHECK((Bytes{ 0x58, 0x00 } == Send(0x58)));
	BOOST_CHECK(ASK_FOR_NOTHING == Send(HEARTBEAT));

	Send(PROBE);
	Connect();
	BOOST_CHECK(ASK_FOR_NOTHING == Send(HEARTBEAT));
}

BOOST_AUTO_TEST_CASE(NewContact_AsksForNoticesAgain)
{
	Connect();
	Send(HEARTBEAT);
	Send(0x58);

	Send(PROBE);
	Connect();
	BOOST_CHECK((Bytes{ 0x1F, 0x02 } == Send(HEARTBEAT)));
	BOOST_CHECK(ALL_CHANGES == Send(0x58));
}

BOOST_AUTO_TEST_SUITE_END()
