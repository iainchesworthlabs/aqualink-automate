#include <chrono>
#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include <boost/test/unit_test.hpp>
#include <nlohmann/json.hpp>

#include "interfaces/icommanddispatcher.h"
#include "jandy/auxillaries/jandy_auxillary_id.h"
#include "jandy/auxillaries/jandy_auxillary_traits_types.h"
#include "jandy/devices/command_dispatcher.h"
#include "jandy/devices/iaq_device.h"
#include "jandy/devices/jandy_device_id.h"
#include "jandy/devices/jandy_device_types.h"
#include "jandy/devices/serial_adapter_device.h"
#include "jandy/messages/jandy_message_ids.h"
#include "kernel/auxillary_devices/auxillary_device.h"
#include "kernel/auxillary_devices/auxillary_status.h"
#include "kernel/auxillary_devices/heater_status.h"
#include "kernel/auxillary_devices/pump_status.h"
#include "kernel/auxillary_traits/auxillary_traits_helpers.h"
#include "kernel/auxillary_traits/auxillary_traits_types.h"
#include "kernel/command_tracker.h"
#include "kernel/data_hub.h"
#include "kernel/equipment_hub.h"

#include "jandy/messages/jandy_message_ack.h"
#include "support/onetouch_test_device.h"
#include "support/unit_test_mockreplayharness.h"
#include "support/unit_test_protocolmessagebuilder.h"

using namespace AqualinkAutomate;
using namespace AqualinkAutomate::Devices;
using namespace std::chrono_literals;

//=============================================================================
// Command outcomes end to end: CommandDispatcher -> controller -> CommandTracker.
//
// "Success" from the dispatcher means accepted. These cases drive the poll traffic
// that sends the command (or fails to) and the panel state that proves it, and check
// the state each command ends in.
//=============================================================================

namespace
{
	using Kernel::CommandState;
	using Result = Interfaces::ICommandDispatcher::CommandResult;
	using Action = Interfaces::ICommandDispatcher::DeviceAction;

	constexpr uint8_t RSSA_ID{ 0x48 };
	constexpr uint8_t IAQ_ID{ 0x33 };

	struct ExpirableSerialAdapter : public SerialAdapterDevice
	{
		using SerialAdapterDevice::SerialAdapterDevice;
		void StopPolling() { CheckWatchdog(Now() + GetTimeout() + 1s); }
	};

	struct ExpirableIAQ : public IAQDevice
	{
		using IAQDevice::IAQDevice;
		void StopPolling() { CheckWatchdog(Now() + GetTimeout() + 1s); }
	};

	struct OutcomeFixture
	{
		OutcomeFixture()
			: data_hub(harness.DataHub())
			, equipment_hub(harness.HubLocatorRef().Find<Kernel::EquipmentHub>())
			, tracker(std::make_shared<Kernel::CommandTracker>())
			, dispatcher(data_hub, equipment_hub, tracker)
		{
			// The dispatcher refuses a setpoint until the panel has shown its unit.
			data_hub->SystemTemperatureUnits(Kernel::TemperatureUnits::Fahrenheit);
		}

		template<typename Device>
		Device* AddController(uint8_t id)
		{
			auto device = std::make_unique<Device>(std::make_shared<JandyDeviceType>(JandyDeviceId(id)), harness.HubLocatorRef(), /*is_emulated=*/true);
			auto* raw = device.get();
			equipment_hub->AddDevice(std::move(device));
			return raw;
		}

		std::shared_ptr<Kernel::AuxillaryDevice> AddLight(Kernel::AuxillaryStatuses status)
		{
			using namespace Kernel::AuxillaryTraitsTypes;
			auto light = std::make_shared<Kernel::AuxillaryDevice>();
			light->AuxillaryTraits.Set(LabelTrait{}, std::string{ "Pool Light" });
			light->AuxillaryTraits.Set(AuxillaryTypeTrait{}, AuxillaryTypes::Auxillary);
			light->AuxillaryTraits.Set(Auxillaries::JandyAuxillaryId{}, Auxillaries::JandyAuxillaryIds::Aux_3);
			light->AuxillaryTraits.Set(AuxillaryStatusTrait{}, status);
			data_hub->Devices.Add(light);
			return light;
		}

		void SetLight(const std::shared_ptr<Kernel::AuxillaryDevice>& light, Kernel::AuxillaryStatuses status)
		{
			light->AuxillaryTraits.Set(Kernel::AuxillaryTraitsTypes::AuxillaryStatusTrait{}, status);
		}

		void Frame(uint8_t id, Messages::JandyMessageIds message, const std::vector<uint8_t>& payload)
		{
			harness.Replay(Test::MessageBuilder::CreateValidChecksummedMessage(id, static_cast<uint8_t>(message), payload));
		}

		void SerialAdapterStatusPoll() { harness.Replay(Test::MessageBuilder::CreateValidChecksummedMessage(RSSA_ID, 0x02, { 0, 0, 0, 0, 0 })); }
		void SerialAdapterDevReady() { harness.Replay(Test::MessageBuilder::CreateValidChecksummedMessage(RSSA_ID, 0x07, { 0, 0 })); }
		void IAQPoll() { Frame(IAQ_ID, Messages::JandyMessageIds::IAQ_Poll, { 0x00 }); }

		Kernel::TrackedCommand Last() const { return tracker->Find(tracker->LastCommandId()).value(); }

		Test::MockReplayHarness harness;
		std::shared_ptr<Kernel::DataHub> data_hub;
		std::shared_ptr<Kernel::EquipmentHub> equipment_hub;
		std::shared_ptr<Kernel::CommandTracker> tracker;
		CommandDispatcher dispatcher;
	};
}
// unnamed namespace

BOOST_FIXTURE_TEST_SUITE(CommandOutcomes_TestSuite, OutcomeFixture)

BOOST_AUTO_TEST_CASE(SerialAdapterToggle_IsAppliedWhenThePanelReportsTheChange)
{
	auto* adapter = AddController<ExpirableSerialAdapter>(RSSA_ID);
	auto light = AddLight(Kernel::AuxillaryStatuses::Off);

	BOOST_REQUIRE(dispatcher.ToggleByLabel("Pool Light") == Result::Success);
	tracker->Poll();
	BOOST_CHECK(CommandState::Queued == Last().state);
	BOOST_CHECK(!Last().sent_at.has_value());

	SerialAdapterStatusPoll();
	tracker->Poll();
	BOOST_CHECK(CommandState::Queued == Last().state);
	BOOST_CHECK(Last().sent_at.has_value());

	SetLight(light, Kernel::AuxillaryStatuses::On);
	tracker->Poll();
	BOOST_CHECK(CommandState::Applied == Last().state);

	// The controller's own list shows the final state.
	const auto recent = adapter->DescribeDiagnostics()["recent_commands"];
	BOOST_REQUIRE_EQUAL(recent.size(), 1u);
	BOOST_CHECK_EQUAL(recent[0]["state"].get<std::string>(), "Applied");
	BOOST_CHECK_EQUAL(recent[0]["command_id"].get<std::string>(), Last().id);
	BOOST_CHECK_EQUAL(recent[0]["outcome"].get<std::string>(), "Success");
}

BOOST_AUTO_TEST_CASE(SerialAdapterSetpoint_IsSentOnlyWithItsValue_AndNeedsAFreshReport)
{
	AddController<ExpirableSerialAdapter>(RSSA_ID);
	data_hub->PoolTempSetpoint(Kernel::Temperature::ConvertToTemperatureInFahrenheit(82));

	BOOST_REQUIRE(dispatcher.SetPoolSetpoint(82) == Result::Success);
	SerialAdapterStatusPoll();
	BOOST_CHECK(!Last().sent_at.has_value());
	SerialAdapterDevReady();
	BOOST_CHECK(Last().sent_at.has_value());

	// The value reported before the command proves nothing.
	tracker->Poll();
	BOOST_CHECK(CommandState::Queued == Last().state);

	tracker->Poll(std::chrono::steady_clock::now() + Kernel::CommandTracker::CONFIRM_TIMEOUT + 1s);
	BOOST_CHECK(CommandState::Unconfirmed == Last().state);
}

BOOST_AUTO_TEST_CASE(SerialAdapterPollingStops_OnlyTheUnsentCommandFails)
{
	auto* adapter = AddController<ExpirableSerialAdapter>(RSSA_ID);
	AddLight(Kernel::AuxillaryStatuses::Off);

	BOOST_REQUIRE(dispatcher.CommandByLabel("Pool Light", Action::On) == Result::Success);
	const auto light_command = tracker->LastCommandId();
	BOOST_REQUIRE(dispatcher.SetSpaSetpoint(100) == Result::Success);

	SerialAdapterStatusPoll();
	adapter->StopPolling();

	BOOST_CHECK(CommandState::Queued == tracker->Find(light_command)->state);
	BOOST_CHECK(CommandState::Failed == Last().state);
	BOOST_CHECK(!Last().detail.empty());
}

BOOST_AUTO_TEST_CASE(RejectedCommand_IsNotTracked)
{
	AddLight(Kernel::AuxillaryStatuses::Off);
	BOOST_CHECK(dispatcher.ToggleByLabel("Pool Light") != Result::Success);
	BOOST_CHECK(tracker->LastCommandId().empty());
}

BOOST_AUTO_TEST_CASE(IAQSetpoint_IsSentWhenThePanelTakesTheValue)
{
	AddController<ExpirableIAQ>(IAQ_ID);
	IAQPoll();   // a controller that the panel does not poll takes no commands
	BOOST_REQUIRE(dispatcher.SetPoolSetpoint(82) == Result::Success);

	for (int i = 0; i < 4; ++i)
	{
		IAQPoll();
	}
	BOOST_CHECK(!Last().sent_at.has_value());

	Frame(IAQ_ID, Messages::JandyMessageIds::IAQ_ControlReady, {});
	BOOST_CHECK(Last().sent_at.has_value());
}

BOOST_AUTO_TEST_CASE(IAQSetpoint_FailsWhenThePanelNeverAsksForTheValue)
{
	AddController<ExpirableIAQ>(IAQ_ID);
	IAQPoll();   // a controller that the panel does not poll takes no commands
	BOOST_REQUIRE(dispatcher.SetPoolSetpoint(82) == Result::Success);
	for (int i = 0; i < 100; ++i)
	{
		IAQPoll();
	}
	BOOST_CHECK(CommandState::Failed == Last().state);
}

BOOST_AUTO_TEST_CASE(IAQPageButton_IsUnconfirmedOnceSent)
{
	AddController<ExpirableIAQ>(IAQ_ID);
	IAQPoll();   // a controller that the panel does not poll takes no commands
	BOOST_REQUIRE(dispatcher.SelectIAQPageButton(3) == Result::Success);
	BOOST_CHECK(CommandState::Queued == Last().state);
	IAQPoll();
	BOOST_CHECK(CommandState::Unconfirmed == Last().state);
}

BOOST_AUTO_TEST_CASE(Chlorinator_TheOptimisticWriteIsNotEvidence)
{
	using namespace Kernel::AuxillaryTraitsTypes;

	auto* iaq = AddController<ExpirableIAQ>(IAQ_ID);
	IAQPoll();   // a controller that the panel does not poll takes no commands
	auto chlorinator = std::make_shared<Kernel::AuxillaryDevice>();
	chlorinator->AuxillaryTraits.Set(AuxillaryTypeTrait{}, AuxillaryTypes::Chlorinator);
	chlorinator->AuxillaryTraits.Set(ChlorinatorPoolSetpointTrait{}, uint8_t{ 45 });
	data_hub->Devices.Add(chlorinator);

	BOOST_REQUIRE(dispatcher.SetChlorinatorPercentage(60, Kernel::BodyOfWaterIds::Pool) == Result::Success);
	BOOST_CHECK(chlorinator->AuxillaryTraits.TryGet(ChlorinatorPoolSetpointTrait{}) == 60);           // shown at once...
	tracker->Poll();
	BOOST_CHECK(CommandState::Queued == Last().state);                                                 // ...but not proven

	iaq->StopPolling();
	BOOST_CHECK(CommandState::Failed == Last().state);
	BOOST_CHECK(chlorinator->AuxillaryTraits.TryGet(ChlorinatorPoolSetpointTrait{}) == 45);           // the old value again

	// What the panel reports is kept apart from what was written.
	const auto before = std::chrono::system_clock::now();
	BOOST_CHECK(!data_hub->ChlorinatorSetpointReportedSince(Kernel::BodyOfWaterIds::Pool, 60, before));
	data_hub->NoteChlorinatorSetpointReported(Kernel::BodyOfWaterIds::Pool, 60);
	BOOST_CHECK(data_hub->ChlorinatorSetpointReportedSince(Kernel::BodyOfWaterIds::Pool, 60, before));
	BOOST_CHECK(!data_hub->ChlorinatorSetpointReportedSince(Kernel::BodyOfWaterIds::Spa, 60, before));
	BOOST_CHECK(!data_hub->ChlorinatorSetpointReportedSince(Kernel::BodyOfWaterIds::Pool, 65, before));
}

// With no flow, the cell reports 0%, so only the page of the panel can confirm the new level.
BOOST_AUTO_TEST_CASE(IAQChlorinator_ThePageOfThePanelDecidesTheResult)
{
	using namespace Kernel::AuxillaryTraitsTypes;
	constexpr uint8_t PAGE_AQUAPURE{ 0x30 };
	constexpr uint8_t PAGE_HOME{ 0x01 };
	constexpr uint8_t SUBMIT_KEY{ 0x80 };
	constexpr uint8_t HOME_KEY{ 0x01 };

	AddController<ExpirableIAQ>(IAQ_ID);
	IAQPoll();
	auto chlorinator = std::make_shared<Kernel::AuxillaryDevice>();
	chlorinator->AuxillaryTraits.Set(AuxillaryTypeTrait{}, AuxillaryTypes::Chlorinator);
	data_hub->Devices.Add(chlorinator);

	uint8_t key{ 0 };
	const boost::signals2::scoped_connection keys = Messages::JandyMessage_Ack::GetPublisher()->connect(
		[&key](std::reference_wrapper<const Messages::JandyMessage_Ack> reply)
		{
			std::vector<uint8_t> contents;
			BOOST_CHECK(reply.get().SerializeContents(contents));
			key = contents.at(1);
		});

	const auto row = [this](const std::string& text)
		{
			std::vector<uint8_t> payload{ 0x00, 0x00, 0x00, 0x01 };
			payload.insert(payload.end(), text.begin(), text.end());
			Frame(IAQ_ID, Messages::JandyMessageIds::IAQ_PageButton, payload);
		};

	const auto run = [&](const std::string& result)
		{
			chlorinator->AuxillaryTraits.Set(ChlorinatorPoolSetpointTrait{}, uint8_t{ 100 });
			Frame(IAQ_ID, Messages::JandyMessageIds::IAQ_PageStart, { PAGE_AQUAPURE });
			row("Pool 100%");
			BOOST_REQUIRE(dispatcher.SetChlorinatorPercentage(95, Kernel::BodyOfWaterIds::Pool) == Result::Success);
			for (int i = 0; (i < 100) && !Last().finished_at.has_value(); ++i)
			{
				key = 0;
				IAQPoll();
				if (SUBMIT_KEY == key)
				{
					Frame(IAQ_ID, Messages::JandyMessageIds::IAQ_ControlReady, {});
					row(result);
				}
				else if (HOME_KEY == key)
				{
					Frame(IAQ_ID, Messages::JandyMessageIds::IAQ_PageStart, { PAGE_HOME });
				}
			}
			return Last().state;
		};

	BOOST_CHECK(CommandState::Applied == run("Pool 95%"));
	BOOST_CHECK(chlorinator->AuxillaryTraits.TryGet(ChlorinatorPoolSetpointTrait{}) == 95);

	BOOST_CHECK(CommandState::Failed == run("Pool 0%"));
	BOOST_CHECK(chlorinator->AuxillaryTraits.TryGet(ChlorinatorPoolSetpointTrait{}) != 95);
}

// A fast panel that the controller has not started to poll must leave the command to another one.
BOOST_AUTO_TEST_CASE(IAQWithoutASession_TakesNoCommand)
{
	auto* iaq = AddController<ExpirableIAQ>(IAQ_ID);
	Frame(IAQ_ID, Messages::JandyMessageIds::Probe, {});
	BOOST_CHECK(dispatcher.SetChlorinatorPercentage(60, Kernel::BodyOfWaterIds::Pool) != Result::Success);

	IAQPoll();
	BOOST_CHECK(dispatcher.SetChlorinatorPercentage(60, Kernel::BodyOfWaterIds::Pool) == Result::Success);

	iaq->StopPolling();
	Frame(IAQ_ID, Messages::JandyMessageIds::Probe, {});
	BOOST_CHECK(dispatcher.SetChlorinatorPercentage(60, Kernel::BodyOfWaterIds::Pool) != Result::Success);
}

BOOST_AUTO_TEST_CASE(OneTouchPollingStops_TheGoalFails)
{
	auto* onetouch = AddController<Test::SeamedOneTouchDevice>(0x40);
	BOOST_REQUIRE(dispatcher.SetPoolSetpoint(82) == Result::Success);
	onetouch->FireWatchdogTimeoutForTest();
	BOOST_CHECK(CommandState::Failed == Last().state);
}

// With no routine Serial Adapter queries, only the OneTouch screen shows service mode. The frames
// are the ones that a real panel sent.
BOOST_AUTO_TEST_CASE(ServiceModeOnTheOneTouchScreen_StopsCommandsOfAllControllers)
{
	using enum Messages::JandyMessageIds;

	constexpr uint8_t ONETOUCH_ID{ 0x41 };
	const auto show_line = [this](uint8_t line, std::string_view text)
	{
		std::vector<uint8_t> payload{ line };
		payload.insert(payload.end(), text.begin(), text.end());
		Frame(ONETOUCH_ID, MessageLong, payload);
	};
	const auto poll = [this] { Frame(ONETOUCH_ID, Status, { 0, 0, 0, 0, 0 }); };

	AddController<ExpirableSerialAdapter>(RSSA_ID);
	AddController<OneTouchDevice>(ONETOUCH_ID);
	SerialAdapterStatusPoll();
	BOOST_REQUIRE(dispatcher.SetPoolSetpoint(82) == Result::Success);

	Frame(ONETOUCH_ID, PDA_Clear, { 0, 0 });
	show_line(3, "  Service Mode  ");
	show_line(5, " No  operations ");
	show_line(6, "  allowed here  ");
	BOOST_CHECK(Kernel::EquipmentMode::Normal == data_hub->Mode());

	// The first poll after the page is sufficient.
	poll();
	BOOST_REQUIRE(Kernel::EquipmentMode::Service == data_hub->Mode());
	BOOST_CHECK(dispatcher.SetPoolSetpoint(84) == Result::NoSerialAdapter);
	BOOST_CHECK(dispatcher.SetHeaterMode(Kernel::BodyOfWaterIds::Pool, true) == Result::NoSerialAdapter);
	BOOST_CHECK(dispatcher.SetChlorinatorPercentage(50, Kernel::BodyOfWaterIds::Pool) == Result::NoSerialAdapter);

	// The panel also shows this page for some seconds during service mode. The commands stay off.
	Frame(ONETOUCH_ID, PDA_Clear, { 0, 0 });
	show_line(0, "Equipment Status");
	poll();
	BOOST_CHECK(Kernel::EquipmentMode::Service == data_hub->Mode());
	BOOST_CHECK(dispatcher.SetPoolSetpoint(84) == Result::NoSerialAdapter);

	// The home page shows that somebody ended service mode.
	Frame(ONETOUCH_ID, PDA_Clear, { 0, 0 });
	show_line(9, "Equipment ON/OFF");
	show_line(10, "OneTouch  ON/OFF");
	show_line(11, "   Menu / Help  ");
	poll();
	BOOST_CHECK(Kernel::EquipmentMode::Normal == data_hub->Mode());
	BOOST_CHECK(dispatcher.SetPoolSetpoint(84) == Result::Success);
}

BOOST_AUTO_TEST_CASE(RepliesPaused_CommandsAreRefused_AndTheWaitingOneFails)
{
	auto* adapter = AddController<ExpirableSerialAdapter>(RSSA_ID);
	SerialAdapterStatusPoll();
	BOOST_REQUIRE(dispatcher.SetPoolSetpoint(82) == Result::Success);

	data_hub->RepliesPausedFor = 60s;
	adapter->LimitReplies(Capabilities::ReplyLimit::EmptyOnly);
	BOOST_CHECK(CommandState::Failed == Last().state);
	BOOST_CHECK(dispatcher.SetPoolSetpoint(84) == Result::NoSerialAdapter);
	BOOST_CHECK(dispatcher.SetChlorinatorPercentage(50, Kernel::BodyOfWaterIds::Pool) == Result::NoSerialAdapter);

	data_hub->RepliesPausedFor.reset();
	adapter->LimitReplies(Capabilities::ReplyLimit::None);
	BOOST_CHECK(dispatcher.SetPoolSetpoint(84) == Result::Success);
}

BOOST_AUTO_TEST_CASE(CirculationMode_TheDefaultModeIsNotEvidence)
{
	AddController<ExpirableSerialAdapter>(RSSA_ID);
	BOOST_REQUIRE(Kernel::CirculationModes::Pool == data_hub->CirculationMode);
	BOOST_REQUIRE(dispatcher.SetCirculationMode(Kernel::CirculationModes::Pool) == Result::Success);
	tracker->Poll();
	BOOST_CHECK(CommandState::Queued == Last().state);

	data_hub->SetCirculationMode(Kernel::CirculationModes::Pool);
	tracker->Poll();
	BOOST_CHECK(CommandState::Applied == Last().state);
}

BOOST_AUTO_TEST_CASE(ReportedOnState_OnlyAnswersForAClearStatus)
{
	using namespace Kernel::AuxillaryTraitsTypes;

	Kernel::AuxillaryDevice pump;
	BOOST_CHECK(!ReportedOnState(pump).has_value());
	pump.AuxillaryTraits.Set(AuxillaryTypeTrait{}, AuxillaryTypes::Pump);
	BOOST_CHECK(!ReportedOnState(pump).has_value());
	pump.AuxillaryTraits.Set(PumpStatusTrait{}, Kernel::PumpStatuses::Running);
	BOOST_CHECK(ReportedOnState(pump) == true);

	Kernel::AuxillaryDevice heater;
	heater.AuxillaryTraits.Set(AuxillaryTypeTrait{}, AuxillaryTypes::Heater);
	heater.AuxillaryTraits.Set(HeaterStatusTrait{}, Kernel::HeaterStatuses::Enabled);
	BOOST_CHECK(ReportedOnState(heater) == true);
	heater.AuxillaryTraits.Set(HeaterStatusTrait{}, Kernel::HeaterStatuses::Off);
	BOOST_CHECK(ReportedOnState(heater) == false);

	Kernel::AuxillaryDevice aux;
	aux.AuxillaryTraits.Set(AuxillaryTypeTrait{}, AuxillaryTypes::Auxillary);
	aux.AuxillaryTraits.Set(AuxillaryStatusTrait{}, Kernel::AuxillaryStatuses::Pending);
	BOOST_CHECK(!ReportedOnState(aux).has_value());
}

BOOST_AUTO_TEST_SUITE_END()
