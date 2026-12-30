#include <chrono>
#include <cstdint>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include <boost/signals2.hpp>
#include <boost/test/unit_test.hpp>
#include <nlohmann/json.hpp>

#include "jandy/devices/serial_adapter_device.h"
#include "devices/device_status.h"
#include "jandy/devices/jandy_device_id.h"
#include "jandy/devices/jandy_device_types.h"
#include "jandy/devices/capabilities/actuation_types.h"
#include "jandy/auxillaries/jandy_auxillary_id.h"
#include "jandy/auxillaries/jandy_auxillary_traits_types.h"
#include "jandy/messages/jandy_message_ack.h"
#include "jandy/messages/jandy_message_ids.h"
#include "jandy/messages/serial_adapter/serial_adapter_message_dev_status.h"
#include "kernel/circulation.h"
#include "kernel/data_hub.h"
#include "kernel/pool_configurations.h"
#include "equipment/jandy_equipment.h"
#include "kernel/system_boards.h"
#include "kernel/temperature.h"
#include "kernel/auxillary_devices/auxillary_device.h"
#include "kernel/auxillary_devices/auxillary_status.h"
#include "kernel/auxillary_devices/pump_status.h"
#include "kernel/auxillary_traits/auxillary_traits_types.h"

#include "support/unit_test_mockreplayharness.h"
#include "support/unit_test_protocolmessagebuilder.h"

using namespace AqualinkAutomate;
using namespace AqualinkAutomate::Devices;
using namespace AqualinkAutomate::Messages;

//=============================================================================
// SerialAdapterDevice -- the inbound slot / poll-ACK branches.
//
// The existing suite drives the public queue API and the aux-discovery span; it
// never delivers a master poll (CMD_STATUS 0x02 / Probe 0x00 / DEV_READY 0x07) to
// the adapter, so the round-robin status query, the pending-command drain, the
// DEV_READY two-step handshake, presence gating and the DevStatus field decodes
// were all unexercised. These cases replay real frames through the full protocol
// stack (MockReplayHarness) and observe the ACK the emulated adapter puts on the
// wire via the JandyMessage_Ack send-publisher.
//=============================================================================

namespace
{
	namespace Aux = AqualinkAutomate::Auxillaries;
	namespace Traits = AqualinkAutomate::Kernel::AuxillaryTraitsTypes;

	constexpr uint8_t RSSA_ID = 0x48;
	constexpr uint8_t CMD_PROBE = 0x00;
	constexpr uint8_t CMD_ACK = 0x01;
	constexpr uint8_t CMD_STATUS = 0x02;
	constexpr uint8_t CMD_DEV_READY = 0x07;
	constexpr uint8_t CMD_DEV_STATUS = 0x13;
	constexpr uint8_t CMD_UNKNOWN_1B = 0x1B;

	constexpr uint8_t CMD_TYPE_QUERY = 0x05;
	constexpr uint8_t CMD_TYPE_SET_OFF = 0x80;
	constexpr uint8_t CMD_TYPE_SET_ON = 0x81;
	constexpr uint8_t CMD_TYPE_READY_SP = 0x35;

	constexpr uint8_t DEVICE_REPLY = 0x03;   // status type of a reply about a relay

	constexpr uint8_t AUX_ID_OFFSET = SerialAdapterMessage_DevStatus::SERIALADAPTER_AUX_ID_OFFSET;

	using Frame = std::vector<uint8_t>;

	// A master CMD_STATUS (0x02) poll addressed to the adapter (minimum 5-byte status payload).
	// The lights are two bits each, and light 1 is in the lowest bits of the first byte.
	// On the wire, a zero follows each data byte 0x10. The light of a pump that runs is 0x10.
	Frame StatusPollWithData(const std::vector<uint8_t>& data)
	{
		const auto message = Test::MessageBuilder::CreateValidChecksummedMessage(RSSA_ID, CMD_STATUS, data);
		std::vector<uint8_t> frame(message.begin(), message.begin() + 4);
		for (auto it = message.begin() + 4; it != message.end() - 2; ++it)
		{
			frame.push_back(*it);
			if (0x10 == *it) { frame.push_back(0x00); }
		}
		frame.insert(frame.end(), message.end() - 2, message.end());
		return frame;
	}

	Frame StatusPollWithLights(const std::vector<uint8_t>& lights_on, uint8_t light_flashing = 0)
	{
		std::vector<uint8_t> data(5, 0x00);
		for (const auto light : lights_on)
		{
			data[(light - 1) / 4] |= static_cast<uint8_t>(0x01 << (2 * ((light - 1) % 4)));
		}
		if (0 != light_flashing)
		{
			data[(light_flashing - 1) / 4] |= static_cast<uint8_t>(0x02 << (2 * ((light_flashing - 1) % 4)));
		}

		return StatusPollWithData(data);
	}

	Frame StatusPoll() { return Test::MessageBuilder::CreateValidChecksummedMessage(RSSA_ID, CMD_STATUS, { 0x00, 0x00, 0x00, 0x00, 0x00 }); }
	Frame Probe() { return Test::MessageBuilder::CreateValidChecksummedMessage(RSSA_ID, CMD_PROBE, {}); }
	Frame DevReady() { return Test::MessageBuilder::CreateValidChecksummedMessage(RSSA_ID, CMD_DEV_READY, { 0x00, 0x00 }); }
	Frame UnknownFrame() { return Test::MessageBuilder::CreateValidChecksummedMessage(RSSA_ID, CMD_UNKNOWN_1B, { 0x00 }); }
	Frame AckToAdapter() { return Test::MessageBuilder::CreateValidChecksummedMessage(RSSA_ID, CMD_ACK, { 0x00, 0x00 }); }

	// An RSSA_DevStatus (0x13) reply. Full-message layout: [4]=status type, [5..7]=fields.
	Frame DevStatus(uint8_t status_type, uint8_t b5, uint8_t b6, uint8_t b7 = 0x00)
	{
		return Test::MessageBuilder::CreateValidChecksummedMessage(RSSA_ID, CMD_DEV_STATUS, { status_type, b5, b6, b7 });
	}

	// A DevStatus carrying a SystemTemperatureCommands value in the shared value slot ([6]).
	Frame TempStatus(SerialAdapter_SystemTemperatureCommands stc, uint8_t value)
	{
		return DevStatus(static_cast<uint8_t>(stc), 0x00, value);
	}

	// Records every ACK the emulated adapter transmits: (raw ack_type byte, data byte).
	//
	// The raw bytes are recovered via SerializeContents (the idiom used by
	// test/integration/devices/test_serial_adapter_device_commands.cpp) rather than via
	// JandyMessage_Ack::AckType(): that accessor runs the byte through
	// magic_enum::enum_cast<AckTypes> and collapses every value not named in AckTypes to
	// AckTypes::Unknown (0xFF). Nearly all of the RSSA status/setpoint codes asserted here
	// (POOLSP 0x05, SPASP 0x07, OPMODE 0x0D, CLEANR 0x10, ...) are absent from AckTypes, so
	// reading them through AckType() would compare 0xFF against everything.
	struct AckRecorder
	{
		AckRecorder()
		{
			connection = JandyMessage_Ack::GetPublisher()->connect(
				[this](std::reference_wrapper<const JandyMessage_Ack> r)
				{
					std::vector<uint8_t> serialised;
					r.get().SerializeContents(serialised);
					if (2u <= serialised.size())
					{
						acks.emplace_back(serialised[0], serialised[1]);
					}
				});
		}

		std::vector<std::pair<uint8_t, uint8_t>> acks;
		boost::signals2::scoped_connection connection;
	};

	// Identify the panel exactly as the OneTouch version-page scrape does (RS-8 Combo: 7 aux, 1 centre).
	void IdentifyAsRS8Combo(Kernel::DataHub& data_hub)
	{
		data_hub.SystemBoard = Kernel::SystemBoards::RS8_Combo;
		data_hub.ExpectedAuxillaryCount = 7;
		data_hub.ExpectedPowerCenterCount = 1;
	}

	std::shared_ptr<Kernel::AuxillaryDevice> MakeTypedDevice(Traits::AuxillaryTypes type, const std::string& label)
	{
		auto device = std::make_shared<Kernel::AuxillaryDevice>();
		device->AuxillaryTraits.Set(Traits::AuxillaryTypeTrait{}, type);
		device->AuxillaryTraits.Set(Traits::LabelTrait{}, std::string{ label });
		return device;
	}

	// Fires the watchdog exactly as Restartable::PollAll() would after the timeout has elapsed.
	struct ExpirableSerialAdapterDevice : public SerialAdapterDevice
	{
		using SerialAdapterDevice::SerialAdapterDevice;
		void FireWatchdogTimeout() { CheckWatchdog(Now() + GetTimeout() + std::chrono::seconds(1)); }
	};

	struct AdapterFixture
	{
		AdapterFixture() :
			id(std::make_shared<JandyDeviceType>(JandyDeviceId(RSSA_ID)))
		{
		}

		Test::MockReplayHarness harness;
		std::shared_ptr<JandyDeviceType> id;
		AckRecorder recorder;
	};
}
// unnamed namespace

BOOST_FIXTURE_TEST_SUITE(SerialAdapterDevice_Branches_TestSuite, AdapterFixture)

//-----------------------------------------------------------------------------
// CMD_STATUS poll: pending command drain, then the round-robin status query
//-----------------------------------------------------------------------------

BOOST_AUTO_TEST_CASE(StatusPoll_DrainsQueuedCommand_ThenQueriesNextStatusType)
{
	SerialAdapterDevice device(id, harness.HubLocatorRef(), /*is_emulated=*/true);

	device.QueueSetpointCommand(SerialAdapter_SystemTemperatureCommands::POOLSP, 82);
	BOOST_CHECK(device.DescribeDiagnostics()["has_pending_command"].get<bool>());

	// The first poll after the queue carries the pending command.
	harness.Replay(StatusPoll());
	BOOST_REQUIRE_EQUAL(recorder.acks.size(), 1u);
	BOOST_CHECK_EQUAL(static_cast<int>(recorder.acks[0].first), static_cast<int>(SerialAdapter_SystemTemperatureCommands::POOLSP));
	BOOST_CHECK_EQUAL(static_cast<int>(recorder.acks[0].second), 82);
	BOOST_CHECK(!device.DescribeDiagnostics()["has_pending_command"].get<bool>());

	// With nothing pending the next poll asks for the first status type in the rotation:
	// OPTIONS (MODEL is dropped from the rotation at construction) with the Query code.
	harness.Replay(StatusPoll());
	BOOST_REQUIRE_EQUAL(recorder.acks.size(), 2u);
	BOOST_CHECK_EQUAL(static_cast<int>(recorder.acks[1].first), static_cast<int>(SerialAdapter_SystemConfigurationStatuses::OPTIONS));
	BOOST_CHECK_EQUAL(static_cast<int>(recorder.acks[1].second), static_cast<int>(CMD_TYPE_QUERY));

	// ...and then advances to the next entry (OPMODE).
	harness.Replay(StatusPoll());
	BOOST_REQUIRE_EQUAL(recorder.acks.size(), 3u);
	BOOST_CHECK_EQUAL(static_cast<int>(recorder.acks[2].first), static_cast<int>(SerialAdapter_SystemConfigurationStatuses::OPMODE));
}

// A late query can act as "line down" in the OneTouch's slot, so none is sent while that device
// uses the menu. A command is still sent.
BOOST_AUTO_TEST_CASE(StatusPoll_WhileTheMenuIsInUse_SendsCommandsButNoQueries)
{
	SerialAdapterDevice device(id, harness.HubLocatorRef(), /*is_emulated=*/true);
	auto data_hub = harness.HubLocatorRef().Find<Kernel::DataHub>();
	const auto now = Kernel::DataHub::MenuClock::now();

	data_hub->NoteMenuInUse(now);
	harness.Replay(StatusPoll());
	BOOST_REQUIRE_EQUAL(recorder.acks.size(), 1u);
	BOOST_CHECK_EQUAL(static_cast<int>(recorder.acks[0].first), 0);
	BOOST_CHECK_EQUAL(static_cast<int>(recorder.acks[0].second), 0);
	BOOST_CHECK(data_hub->IsAdapterQuiet());

	device.QueueSetpointCommand(SerialAdapter_SystemTemperatureCommands::POOLSP, 82);
	harness.Replay(StatusPoll());
	BOOST_REQUIRE_EQUAL(recorder.acks.size(), 2u);
	BOOST_CHECK_EQUAL(static_cast<int>(recorder.acks[1].second), 82);

	// When the menu is free again, the rotation continues where it stopped.
	data_hub->NoteMenuInUse(now - Kernel::DataHub::MENU_QUIET_PERIOD);
	harness.Replay(StatusPoll());
	BOOST_REQUIRE_EQUAL(recorder.acks.size(), 3u);
	BOOST_CHECK_EQUAL(static_cast<int>(recorder.acks[2].first), static_cast<int>(SerialAdapter_SystemConfigurationStatuses::OPTIONS));
	BOOST_CHECK_EQUAL(static_cast<int>(recorder.acks[2].second), static_cast<int>(CMD_TYPE_QUERY));
	BOOST_CHECK(!data_hub->IsAdapterQuiet());
}

// A limit cancels the commands that wait, and the sweep continues where it stopped.
BOOST_AUTO_TEST_CASE(ReplyLimit_CancelsCommands_AndSendsNoQueries)
{
	using Capabilities::ReplyLimit;
	SerialAdapterDevice device(id, harness.HubLocatorRef(), /*is_emulated=*/true);

	device.QueueSetpointCommand(SerialAdapter_SystemTemperatureCommands::POOLSP, 82);
	device.LimitReplies(ReplyLimit::EmptyOnly);
	BOOST_CHECK(!device.DescribeDiagnostics()["has_pending_command"].get<bool>());
	device.QueueSetpointCommand(SerialAdapter_SystemTemperatureCommands::POOLSP, 82);
	BOOST_CHECK(!device.DescribeDiagnostics()["has_pending_command"].get<bool>());

	harness.Replay(StatusPoll());
	BOOST_REQUIRE_EQUAL(recorder.acks.size(), 1u);
	BOOST_CHECK((std::pair<uint8_t, uint8_t>{ 0x00, 0x00 } == recorder.acks[0]));

	device.LimitReplies(ReplyLimit::Silent);
	harness.Replay(StatusPoll());
	BOOST_CHECK_EQUAL(recorder.acks.size(), 1u);

	device.LimitReplies(ReplyLimit::None);
	harness.Replay(StatusPoll());
	BOOST_REQUIRE_EQUAL(recorder.acks.size(), 2u);
	BOOST_CHECK_EQUAL(static_cast<int>(recorder.acks[1].first), static_cast<int>(SerialAdapter_SystemConfigurationStatuses::OPTIONS));
}

//-----------------------------------------------------------------------------
// The equipment lights in each poll
//-----------------------------------------------------------------------------

BOOST_AUTO_TEST_CASE(Lights_ReplaceTheQueriesOfARelay_OnceTheyAgreeWithTheReply)
{
	using Auxillaries::JandyAuxillaryIds;

	SerialAdapterDevice device(id, harness.HubLocatorRef(), /*is_emulated=*/true);
	const auto data_hub = harness.DataHub();
	IdentifyAsRS8Combo(*data_hub);

	const uint8_t aux_5 = static_cast<uint8_t>(JandyAuxillaryIds::Aux_5) + AUX_ID_OFFSET;
	constexpr uint8_t LIGHT_OF_AUX_5{ 8 };

	const auto is_on = [&data_hub]
	{
		const auto relay = data_hub->Devices.FindById(Auxillaries::AuxStableId(JandyAuxillaryIds::Aux_5));
		BOOST_REQUIRE(nullptr != relay);
		return Kernel::AuxillaryStatuses::On == relay->AuxillaryTraits.TryGet(Traits::AuxillaryStatusTrait{});
	};
	const auto queries_for_aux_5 = [&](int polls, const std::vector<uint8_t>& poll)
	{
		recorder.acks.clear();
		for (int i = 0; i < polls; ++i) { harness.Replay(poll); }
		return std::ranges::count(recorder.acks, std::pair<uint8_t, uint8_t>{ 0x00, aux_5 });
	};

	// A light alone does not create equipment.
	harness.Replay(StatusPollWithLights({ LIGHT_OF_AUX_5 }));
	BOOST_CHECK(nullptr == data_hub->Devices.FindById(Auxillaries::AuxStableId(JandyAuxillaryIds::Aux_5)));

	// The panel says "off" for the relay, and the next poll agrees.
	harness.Replay(DevStatus(DEVICE_REPLY, 0x00, 0x00, aux_5));
	BOOST_CHECK(!is_on());
	harness.Replay(StatusPoll());

	// From now on, each poll shows the state.
	harness.Replay(StatusPollWithLights({ LIGHT_OF_AUX_5 }));
	BOOST_CHECK(is_on());
	harness.Replay(StatusPoll());
	BOOST_CHECK(!is_on());

	// The query stops, except for a check from time to time.
	const auto queries = queries_for_aux_5(600, StatusPoll());
	BOOST_CHECK_GE(queries, 1);
	BOOST_CHECK_LE(queries, 6);
}

BOOST_AUTO_TEST_CASE(Lights_ThatDisagreeWithTheReply_AreNotUsed)
{
	using Auxillaries::JandyAuxillaryIds;

	SerialAdapterDevice device(id, harness.HubLocatorRef(), /*is_emulated=*/true);
	const auto data_hub = harness.DataHub();
	IdentifyAsRS8Combo(*data_hub);

	const uint8_t aux_5 = static_cast<uint8_t>(JandyAuxillaryIds::Aux_5) + AUX_ID_OFFSET;
	harness.Replay(StatusPoll());   // the app answers, so the replies are for the app
	for (int i = 0; i < 3; ++i)
	{
		harness.Replay(DevStatus(DEVICE_REPLY, 0x00, 0x01, aux_5));   // on
		harness.Replay(StatusPoll());                   // the light is off
	}

	const auto relay = data_hub->Devices.FindById(Auxillaries::AuxStableId(JandyAuxillaryIds::Aux_5));
	BOOST_REQUIRE(nullptr != relay);
	BOOST_CHECK(Kernel::AuxillaryStatuses::On == relay->AuxillaryTraits.TryGet(Traits::AuxillaryStatusTrait{}));

	recorder.acks.clear();
	for (int i = 0; i < 60; ++i) { harness.Replay(StatusPoll()); }
	BOOST_CHECK_GE(std::ranges::count(recorder.acks, std::pair<uint8_t, uint8_t>{ 0x00, aux_5 }), 1);
}

BOOST_AUTO_TEST_CASE(Lights_ShowThePumpSpaAndHeaters)
{
	using SerialAdapter::LightPicture;

	SerialAdapterDevice device(id, harness.HubLocatorRef(), /*is_emulated=*/true);
	const auto data_hub = harness.DataHub();
	data_hub->PoolConfiguration = Kernel::PoolConfigurations::DualBody_SharedEquipment;

	const auto pump = MakeTypedDevice(Traits::AuxillaryTypes::Pump, "Filter Pump");
	pump->AuxillaryTraits.Set(Traits::PumpTypeTrait{}, Kernel::PumpTypes::FilterCirculation);
	const auto heater = MakeTypedDevice(Traits::AuxillaryTypes::Heater, "Pool Heat");
	data_hub->Devices.Add(pump);
	data_hub->Devices.Add(heater);

	const auto heater_status = [&heater] { return heater->AuxillaryTraits.TryGet(Traits::HeaterStatusTrait{}); };

	// The option switches S1 #4 and #5 each switch the heater cooldown off. A panel with a heat pump has only #8 on.
	for (const auto& [switches, is_disabled] : { std::pair<uint8_t, bool>{ 0x08, true }, { 0x10, true }, { 0x80, false } })
	{
		harness.Replay(DevStatus(static_cast<uint8_t>(SerialAdapter_SystemConfigurationStatuses::OPTIONS), 0x00, switches));
		BOOST_CHECK_EQUAL(data_hub->IsHeaterCooldownDisabled, is_disabled);
	}

	harness.Replay(StatusPollWithLights({ LightPicture::FILTER_PUMP, LightPicture::SPA, LightPicture::POOL_HEATER_ENABLED }));
	BOOST_CHECK(Kernel::PumpStatuses::Running == pump->AuxillaryTraits.TryGet(Traits::PumpStatusTrait{}));
	BOOST_CHECK(Kernel::CirculationModes::Spa == data_hub->CirculationMode);
	BOOST_CHECK(Kernel::HeaterStatuses::Enabled == heater_status());

	harness.Replay(StatusPollWithLights({ LightPicture::FILTER_PUMP, LightPicture::POOL_HEATER_ENABLED, LightPicture::POOL_HEATER_HEATING }));
	BOOST_CHECK(Kernel::CirculationModes::Pool == data_hub->CirculationMode);
	BOOST_CHECK(Kernel::HeaterStatuses::Heating == heater_status());

	// The pump light flashes while the panel delays the switch-off, to let the heater cool down.
	harness.Replay(StatusPollWithLights({ LightPicture::POOL_HEATER_ENABLED }, LightPicture::FILTER_PUMP));
	BOOST_CHECK(data_hub->HeaterCooldown().has_value());
	BOOST_CHECK(Kernel::PumpStatuses::Running == pump->AuxillaryTraits.TryGet(Traits::PumpStatusTrait{}));
	harness.Replay(StatusPollWithLights({ LightPicture::FILTER_PUMP, LightPicture::POOL_HEATER_ENABLED }));
	BOOST_CHECK(!data_hub->HeaterCooldown().has_value());

	harness.Replay(StatusPoll());
	BOOST_CHECK(Kernel::PumpStatuses::Off == pump->AuxillaryTraits.TryGet(Traits::PumpStatusTrait{}));
	BOOST_CHECK(Kernel::HeaterStatuses::Off == heater_status());
}

// The lights of the training emulator set to RS-2/10 Dual (T.0.1), recorded on 2026-12-29.
BOOST_AUTO_TEST_CASE(Lights_OfSeparateEquipment_ShowThePumpThatStaysOnAfterHeating)
{
	using CooldownReason = Kernel::DataHub::CooldownReason;

	SerialAdapterDevice device(id, harness.HubLocatorRef(), /*is_emulated=*/true);
	const auto data_hub = harness.DataHub();

	const auto add_pump = [&data_hub](const char* label)
	{
		const auto pump = MakeTypedDevice(Traits::AuxillaryTypes::Pump, label);
		pump->AuxillaryTraits.Set(Traits::PumpStatusTrait{}, Kernel::PumpStatuses::Running);
		data_hub->Devices.Add(pump);
	};
	add_pump("Pool Pump");
	add_pump("Spa Pump");
	const auto heater = MakeTypedDevice(Traits::AuxillaryTypes::Heater, "Spa Heat");
	data_hub->Devices.Add(heater);
	data_hub->ApplyPoolConfiguration(Kernel::PoolConfigurations::DualBody_DualEquipment);

	const auto cooldown_with = [this, &data_hub](const std::vector<uint8_t>& lights) -> std::optional<CooldownReason>
	{
		harness.Replay(StatusPollWithData(lights));
		data_hub->UpdatePanelActivity();
		return data_hub->HeaterCooldown();
	};

	// A flash without heating before it is not a cooldown.
	BOOST_CHECK(!cooldown_with({ 0x00, 0x18, 0x00, 0x00, 0x00 }).has_value());

	BOOST_CHECK(!cooldown_with({ 0x00, 0x14, 0x00, 0x00, 0x01 }).has_value());
	BOOST_CHECK(Kernel::HeaterStatuses::Heating == heater->AuxillaryTraits.TryGet(Traits::HeaterStatusTrait{}));
	BOOST_CHECK(CooldownReason::SpaModeOff == cooldown_with({ 0x00, 0x18, 0x00, 0x00, 0x00 }));
	BOOST_CHECK(CooldownReason::FilterPumpOff == cooldown_with({ 0x00, 0x24, 0x00, 0x00, 0x00 }));
	BOOST_CHECK(!cooldown_with({ 0x00, 0x14, 0x00, 0x00, 0x00 }).has_value());

	// A shared heater waits for its valves, and both lights flash: no cooldown.
	BOOST_CHECK(!cooldown_with({ 0x00, 0x28, 0x00, 0x40, 0x04 }).has_value());
}

BOOST_AUTO_TEST_CASE(Lights_PositionsDependOnThePanelSize)
{
	using Auxillaries::JandyAuxillaryIds;
	using SerialAdapter::LightForAuxillary;
	using Light = std::optional<uint8_t>;

	BOOST_CHECK(Light{ 5 } == LightForAuxillary(JandyAuxillaryIds::Aux_1, 0));
	BOOST_CHECK(Light{ 9 } == LightForAuxillary(JandyAuxillaryIds::Aux_4, 7));
	BOOST_CHECK(Light{ 2 } == LightForAuxillary(JandyAuxillaryIds::Aux_4, 15));
	BOOST_CHECK(Light{ 1 } == LightForAuxillary(JandyAuxillaryIds::Aux_7, 7));
	BOOST_CHECK(Light{ 9 } == LightForAuxillary(JandyAuxillaryIds::Aux_7, 15));
	BOOST_CHECK(Light{} == LightForAuxillary(JandyAuxillaryIds::Aux_4, 0));   // the size is not known
}

// On a network link, an iAqualink replaces the routine queries after the first full sweep.
BOOST_AUTO_TEST_CASE(StatusPoll_NetworkLinkWithAnIAqualink_SendsNoQueriesAfterTheFirstSweep)
{
	SerialAdapterDevice device(id, harness.HubLocatorRef(), /*is_emulated=*/true);
	auto data_hub = harness.HubLocatorRef().Find<Kernel::DataHub>();
	const auto now = Kernel::DataHub::MenuClock::now();

	const auto last_reply_is_a_query = [&]
	{
		harness.Replay(StatusPoll());
		return std::pair<uint8_t, uint8_t>{ 0x00, 0x00 } != recorder.acks.back();
	};

	data_hub->AdapterQueriesLimited = true;
	data_hub->NoteIAqualinkStatus(now);
	data_hub->NoteOneTouchPoll(now);

	// The first sweep is complete, but the units are not known.
	for (int i = 0; i < 60; ++i)
	{
		BOOST_REQUIRE(last_reply_is_a_query());
	}
	harness.Replay(TempStatus(SerialAdapter_SystemTemperatureCommands::UNITS, 0x00));
	BOOST_CHECK(!last_reply_is_a_query());

	// A command is still sent.
	device.QueueSetpointCommand(SerialAdapter_SystemTemperatureCommands::POOLSP, 82);
	harness.Replay(StatusPoll());
	BOOST_CHECK_EQUAL(static_cast<int>(recorder.acks.back().second), 82);

	// The iAqualink is silent, or the person allows the queries.
	// Then one query goes out, and the next one only after a pause.
	data_hub->NoteIAqualinkStatus(now - Kernel::DataHub::IAQUALINK_STATUS_PERIOD);
	data_hub->NoteAdapterQuery(now - Kernel::DataHub::SLOW_QUERY_PERIOD);
	BOOST_CHECK(last_reply_is_a_query());
	BOOST_CHECK(!last_reply_is_a_query());
	data_hub->NoteAdapterQuery(now - Kernel::DataHub::SLOW_QUERY_PERIOD);
	data_hub->NoteIAqualinkStatus(now);
	BOOST_CHECK(!last_reply_is_a_query());

	// No OneTouch shows the operating mode, so only the adapter can see service mode.
	data_hub->NoteOneTouchPoll(now - Kernel::DataHub::ONETOUCH_POLL_PERIOD);
	BOOST_CHECK(last_reply_is_a_query());
	data_hub->NoteOneTouchPoll(now);
	data_hub->AdapterQueriesLimited = false;
	BOOST_CHECK(last_reply_is_a_query());
}

// In service mode, the adapter asks for the mode once a second and for nothing else.
BOOST_AUTO_TEST_CASE(StatusPoll_InServiceMode_AsksOnlyForTheOperatingMode)
{
	SerialAdapterDevice device(id, harness.HubLocatorRef(), /*is_emulated=*/true);
	auto data_hub = harness.DataHub();
	const auto now = Kernel::DataHub::MenuClock::now();
	const std::pair<uint8_t, uint8_t> no_query{ 0x00, 0x00 };
	const std::pair<uint8_t, uint8_t> mode_query{ static_cast<uint8_t>(SerialAdapter_SystemConfigurationStatuses::OPMODE), CMD_TYPE_QUERY };

	const auto reply_to_poll = [&] { harness.Replay(StatusPoll()); return recorder.acks.back(); };
	const auto panel_reports = [&](SerialAdapter_SCS_OpModes mode) { harness.Replay(DevStatus(static_cast<uint8_t>(SerialAdapter_SystemConfigurationStatuses::OPMODE), 0x00, static_cast<uint8_t>(mode))); };

	data_hub->AdapterQueriesLimited = true;
	data_hub->NoteIAqualinkStatus(now);
	data_hub->NoteOneTouchPoll(now);
	for (int i = 0; i < 60; ++i) { reply_to_poll(); }
	harness.Replay(TempStatus(SerialAdapter_SystemTemperatureCommands::UNITS, 0x00));
	BOOST_REQUIRE(no_query == reply_to_poll());

	// A OneTouch screen shows service mode.
	data_hub->Mode(Kernel::EquipmentMode::Service);
	BOOST_CHECK(mode_query == reply_to_poll());
	BOOST_CHECK(no_query == reply_to_poll());

	// The panel sends no status to an iAqualink in service mode. That does not start the other queries.
	data_hub->NoteIAqualinkStatus(now - Kernel::DataHub::IAQUALINK_STATUS_PERIOD);
	BOOST_CHECK(no_query == reply_to_poll());

	panel_reports(SerialAdapter_SCS_OpModes::Service);
	BOOST_CHECK(Kernel::EquipmentMode::Service == data_hub->Mode());

	// A pause after a late reply also stops this query.
	data_hub->NoteModeQuery(now - Kernel::DataHub::MODE_QUERY_PERIOD);
	device.LimitReplies(Capabilities::ReplyLimit::EmptyOnly);
	BOOST_CHECK(no_query == reply_to_poll());
	device.LimitReplies(Capabilities::ReplyLimit::None);

	BOOST_CHECK(mode_query == reply_to_poll());
	panel_reports(SerialAdapter_SCS_OpModes::Timeout);
	BOOST_CHECK(Kernel::EquipmentMode::TimeOut == data_hub->Mode());

	data_hub->NoteModeQuery(now - Kernel::DataHub::MODE_QUERY_PERIOD);
	BOOST_CHECK(mode_query == reply_to_poll());
	panel_reports(SerialAdapter_SCS_OpModes::Auto);
	BOOST_CHECK(Kernel::EquipmentMode::Normal == data_hub->Mode());

	// The iAqualink gets the status again after service mode.
	data_hub->NoteIAqualinkStatus(now);
	data_hub->NoteModeQuery(now - Kernel::DataHub::MODE_QUERY_PERIOD);
	BOOST_CHECK(no_query == reply_to_poll());
}

BOOST_AUTO_TEST_CASE(OperatingMode_AutoWithoutAnEarlierServiceReply_DoesNotEndServiceMode)
{
	SerialAdapterDevice device(id, harness.HubLocatorRef(), /*is_emulated=*/true);
	harness.Replay(StatusPoll());
	harness.DataHub()->Mode(Kernel::EquipmentMode::Service);

	// The panel does not agree with the screen, so the screen has to end service mode.
	harness.Replay(DevStatus(static_cast<uint8_t>(SerialAdapter_SystemConfigurationStatuses::OPMODE), 0x00, static_cast<uint8_t>(SerialAdapter_SCS_OpModes::Auto)));
	BOOST_CHECK(Kernel::EquipmentMode::Service == harness.DataHub()->Mode());
}

// The same as on a real bus: the notes about the iAqualink and the OneTouch come from messages
// that the controller sends to them.
BOOST_AUTO_TEST_CASE(StatusPoll_NetworkLinkWithARealIAqualinkAndOneTouch_SendsNoQueriesAfterTheFirstSweep)
{
	constexpr uint8_t ONETOUCH_ID = 0x40;
	constexpr uint8_t IAQUALINK_ID = 0x33;
	constexpr uint8_t CMD_IAQ_AUX_STATUS = 0x72;

	const auto build = [](uint8_t destination, uint8_t command, const std::vector<uint8_t>& data) { return Test::MessageBuilder::CreateValidChecksummedMessage(destination, command, data); };
	const auto onetouch_poll = build(ONETOUCH_ID, CMD_STATUS, { 0x00, 0x00, 0x00, 0x00, 0x00 });

	Equipment::JandyEquipment equipment(harness.HubLocatorRef());
	SerialAdapterDevice device(id, harness.HubLocatorRef(), /*is_emulated=*/true);
	harness.DataHub()->AdapterQueriesLimited = true;

	const auto count_queries = [&](int polls)
	{
		recorder.acks.clear();
		for (int i = 0; i < polls; ++i)
		{
			harness.Replay(onetouch_poll);
			harness.Replay(StatusPoll());
		}
		return std::ranges::count_if(recorder.acks, [](const auto& ack) { return std::pair<uint8_t, uint8_t>{ 0x00, 0x00 } != ack; });
	};

	BOOST_CHECK_EQUAL(count_queries(60), 60);
	harness.Replay(TempStatus(SerialAdapter_SystemTemperatureCommands::UNITS, 0x01));
	BOOST_CHECK_EQUAL(count_queries(5), 0);   // a OneTouch gets polls: only one query each 10 s

	// The first message to an address only adds the device. The second one has one relay, Aux 1, that
	// is off and has the name "Jets".
	harness.Replay(build(IAQUALINK_ID, 0x30, {}));
	harness.Replay(build(IAQUALINK_ID, CMD_IAQ_AUX_STATUS, { 0x01, 0x01, 0x00, 0x01, 0x00, 0x00, 0x04, 'J', 'e', 't', 's' }));
	BOOST_CHECK_EQUAL(count_queries(60), 0);

	// After service mode, the panel can continue to show the service page and send no status.
	const auto two_minutes_ago = Kernel::DataHub::MenuClock::now() - Kernel::DataHub::IAQUALINK_STATUS_PERIOD;
	harness.DataHub()->NoteIAqualinkStatus(two_minutes_ago);
	BOOST_CHECK(!harness.DataHub()->IsIAqualinkStuckInService());
	const std::string title{ "Service Mode" };
	harness.Replay(build(IAQUALINK_ID, 0x2D, { title.begin(), title.end() }));
	BOOST_CHECK(harness.DataHub()->IsIAqualinkStuckInService());

	// The next status ends this.
	harness.Replay(build(IAQUALINK_ID, CMD_IAQ_AUX_STATUS, { 0x01, 0x01, 0x00, 0x01, 0x00, 0x00, 0x04, 'J', 'e', 't', 's' }));
	BOOST_CHECK(!harness.DataHub()->IsIAqualinkStuckInService());
}

BOOST_AUTO_TEST_CASE(StatusPolls_WrapTheRotation_AndMarkTheDeviceNormal)
{
	SerialAdapterDevice device(id, harness.HubLocatorRef(), /*is_emulated=*/true);
	BOOST_REQUIRE(DeviceStatus_Initializing{} == device.Status());

	// One full sweep of the status rotation (config + temperature + every aux id) is
	// well under 60 polls; wrapping the cursor promotes the device to Normal.
	for (int i = 0; i < 60; ++i)
	{
		harness.Replay(StatusPoll());
	}

	BOOST_CHECK(DeviceStatus_Normal{} == device.Status());
	BOOST_CHECK_EQUAL(recorder.acks.size(), 60u);

	// Every ack in the sweep was a status query (Query code, or an aux query 0x00/devID).
	for (const auto& [type, data] : recorder.acks)
	{
		const bool is_query = (data == CMD_TYPE_QUERY) || ((type == 0x00) && (data >= AUX_ID_OFFSET));
		BOOST_CHECK(is_query);
		BOOST_CHECK_NE(static_cast<int>(type), 0xFF);   // LEDS: a value that is not known
	}
}

BOOST_AUTO_TEST_CASE(StatusPolls_OnIdentifiedPanel_SkipAuxRelaysTheModelCannotHave)
{
	SerialAdapterDevice device(id, harness.HubLocatorRef(), /*is_emulated=*/true);
	IdentifyAsRS8Combo(*harness.DataHub());

	for (int i = 0; i < 60; ++i)
	{
		harness.Replay(StatusPoll());
	}

	// Aux queries are {ack_type=0x00, data=aux+offset}; on an RS-8 Combo (7 relays, one power
	// centre) banks B/C/D (aux ids 8..31) must never be asked about, but Aux1..7 must be.
	bool saw_bank_a = false;
	for (const auto& [type, data] : recorder.acks)
	{
		if ((type == 0x00) && (data >= AUX_ID_OFFSET))
		{
			const int aux_id = static_cast<int>(data) - static_cast<int>(AUX_ID_OFFSET);
			BOOST_CHECK(aux_id < 8);
			saw_bank_a = saw_bank_a || ((aux_id >= 1) && (aux_id <= 7));
		}
	}
	BOOST_CHECK(saw_bank_a);
	BOOST_CHECK(DeviceStatus_Normal{} == device.Status());
}

//-----------------------------------------------------------------------------
// Probe / Unknown / Ack slots
//-----------------------------------------------------------------------------

BOOST_AUTO_TEST_CASE(Probe_AnswersWithIdleAck_WithoutDrainingTheQueue)
{
	SerialAdapterDevice device(id, harness.HubLocatorRef(), /*is_emulated=*/true);
	device.QueueCommand(0x05, 0x0A);

	// A probe is not a CMD_STATUS: the adapter answers, but the pending command waits for a
	// status poll (m_StatusMessageReceived gates the drain).
	harness.Replay(Probe());
	BOOST_REQUIRE_EQUAL(recorder.acks.size(), 1u);
	BOOST_CHECK_EQUAL(static_cast<int>(recorder.acks[0].first), 0x00);
	BOOST_CHECK_EQUAL(static_cast<int>(recorder.acks[0].second), 0x00);
	BOOST_CHECK(device.DescribeDiagnostics()["has_pending_command"].get<bool>());
}

BOOST_AUTO_TEST_CASE(UnknownFrame_AddressedToAdapter_AnswersWithIdleAck)
{
	SerialAdapterDevice device(id, harness.HubLocatorRef(), /*is_emulated=*/true);

	harness.Replay(UnknownFrame());
	BOOST_REQUIRE_EQUAL(recorder.acks.size(), 1u);
	BOOST_CHECK_EQUAL(static_cast<int>(recorder.acks[0].second), 0x00);
	BOOST_CHECK(device.DescribeDiagnostics()["is_running"].get<bool>());
}

BOOST_AUTO_TEST_CASE(Ack_ObservedForRealAdapter_KeepsWatchdogAlive)
{
	// A passive (non-emulated) adapter registers the Ack slot: seeing the real adapter's ACK
	// at its address only kicks the watchdog; nothing is transmitted.
	SerialAdapterDevice device(id, harness.HubLocatorRef(), /*is_emulated=*/false);

	harness.Replay(AckToAdapter());
	BOOST_CHECK(recorder.acks.empty());
	BOOST_CHECK(device.DescribeDiagnostics()["is_running"].get<bool>());
}

//-----------------------------------------------------------------------------
// DEV_READY: the second half of the two-step setpoint handshake
//-----------------------------------------------------------------------------

BOOST_AUTO_TEST_CASE(DevReady_AfterAddressClaimed_DrainsTheSetSpStep)
{
	SerialAdapterDevice device(id, harness.HubLocatorRef(), /*is_emulated=*/true);

	BOOST_REQUIRE(device.SetSpaSetpoint(100) == Capabilities::ActuationResult::Accepted);
	BOOST_CHECK_EQUAL(device.DescribeDiagnostics()["pending_command_count"].get<uint32_t>(), 2u);

	// CMD_STATUS -> readySP {SPASP, 0x35}; this also claims the bus address.
	harness.Replay(StatusPoll());
	BOOST_REQUIRE_EQUAL(recorder.acks.size(), 1u);
	BOOST_CHECK_EQUAL(static_cast<int>(recorder.acks[0].first), static_cast<int>(SerialAdapter_SystemTemperatureCommands::SPASP));
	BOOST_CHECK_EQUAL(static_cast<int>(recorder.acks[0].second), static_cast<int>(CMD_TYPE_READY_SP));

	// DEV_READY is now SOLICITED (we own the address) -> not a collision; the setSP value
	// {0x00, 100} goes out in reply to THIS poll.
	harness.Replay(DevReady());
	BOOST_REQUIRE_EQUAL(recorder.acks.size(), 2u);
	BOOST_CHECK_EQUAL(static_cast<int>(recorder.acks[1].first), 0x00);
	BOOST_CHECK_EQUAL(static_cast<int>(recorder.acks[1].second), 100);
	BOOST_CHECK(!device.IsEmulationSuppressed());
	BOOST_CHECK_EQUAL(device.DescribeDiagnostics()["pending_command_count"].get<uint32_t>(), 0u);
}

BOOST_AUTO_TEST_CASE(DevReady_ThatArrivedLate_TheSetpointIsSentAgainFromTheStart)
{
	// Regression: the value was counted as sent, although no reply went to the panel.
	SerialAdapterDevice device(id, harness.HubLocatorRef(), /*is_emulated=*/true);
	BOOST_REQUIRE(device.SetSpaSetpoint(100) == Capabilities::ActuationResult::Accepted);
	harness.Replay(StatusPoll());
	BOOST_REQUIRE_EQUAL(recorder.acks.size(), 1u);

	device.HoldReply(true);
	harness.Replay(DevReady());
	BOOST_CHECK_EQUAL(recorder.acks.size(), 1u);
	device.HoldReply(false);

	harness.Replay(StatusPoll());
	harness.Replay(DevReady());
	BOOST_REQUIRE_EQUAL(recorder.acks.size(), 3u);
	BOOST_CHECK_EQUAL(static_cast<int>(recorder.acks[1].first), static_cast<int>(SerialAdapter_SystemTemperatureCommands::SPASP));
	BOOST_CHECK_EQUAL(static_cast<int>(recorder.acks[1].second), static_cast<int>(CMD_TYPE_READY_SP));
	BOOST_CHECK_EQUAL(static_cast<int>(recorder.acks[2].first), 0x00);
	BOOST_CHECK_EQUAL(static_cast<int>(recorder.acks[2].second), 100);
	BOOST_CHECK_EQUAL(device.DescribeDiagnostics()["pending_command_count"].get<uint32_t>(), 0u);
}

//-----------------------------------------------------------------------------
// Queueing several commands between polls
//-----------------------------------------------------------------------------

BOOST_AUTO_TEST_CASE(PoolThenSpaSetpoint_BothReachTheWire)
{
	// Regression: queueing the spa setpoint discarded the pool one, although both callers had
	// been told their command was accepted.
	SerialAdapterDevice device(id, harness.HubLocatorRef(), /*is_emulated=*/true);

	BOOST_REQUIRE(device.SetPoolSetpoint(82) == Capabilities::ActuationResult::Accepted);
	BOOST_REQUIRE(device.SetSpaSetpoint(100) == Capabilities::ActuationResult::Accepted);

	harness.Replay(StatusPoll());
	harness.Replay(DevReady());
	harness.Replay(StatusPoll());
	harness.Replay(DevReady());

	const std::vector<std::pair<uint8_t, uint8_t>> expected{
		{ static_cast<uint8_t>(SerialAdapter_SystemTemperatureCommands::POOLSP), CMD_TYPE_READY_SP }, { 0x00, 82 },
		{ static_cast<uint8_t>(SerialAdapter_SystemTemperatureCommands::SPASP), CMD_TYPE_READY_SP }, { 0x00, 100 } };
	BOOST_CHECK(recorder.acks == expected);
}

BOOST_AUTO_TEST_CASE(SecondCommandForTheSameTarget_ReplacesTheFirst)
{
	SerialAdapterDevice device(id, harness.HubLocatorRef(), /*is_emulated=*/true);

	device.QueueAuxToggleWrite(Auxillaries::JandyAuxillaryIds::Aux_1, true);
	device.QueueAuxToggleWrite(Auxillaries::JandyAuxillaryIds::Aux_2, true);
	device.QueueAuxToggleWrite(Auxillaries::JandyAuxillaryIds::Aux_1, false);
	BOOST_CHECK_EQUAL(device.DescribeDiagnostics()["pending_command_count"].get<uint32_t>(), 2u);

	harness.Replay(StatusPoll());
	harness.Replay(StatusPoll());
	BOOST_REQUIRE_EQUAL(recorder.acks.size(), 2u);
	BOOST_CHECK_EQUAL(static_cast<int>(recorder.acks[0].first), static_cast<int>(CMD_TYPE_SET_ON));
	BOOST_CHECK_EQUAL(static_cast<int>(recorder.acks[1].first), static_cast<int>(CMD_TYPE_SET_OFF));
	BOOST_CHECK(recorder.acks[0].second != recorder.acks[1].second);

	// The same holds for a setpoint whose first step has not been sent yet.
	recorder.acks.clear();
	device.SetPoolSetpoint(80);
	device.SetPoolSetpoint(84);
	BOOST_CHECK_EQUAL(device.DescribeDiagnostics()["pending_command_count"].get<uint32_t>(), 2u);
	harness.Replay(StatusPoll());
	harness.Replay(DevReady());
	BOOST_REQUIRE_EQUAL(recorder.acks.size(), 2u);
	BOOST_CHECK_EQUAL(static_cast<int>(recorder.acks[1].second), 84);
}

BOOST_AUTO_TEST_CASE(CommandsQueuedMidHandshake_DoNotDisturbTheSetSpStep)
{
	SerialAdapterDevice device(id, harness.HubLocatorRef(), /*is_emulated=*/true);

	device.SetPoolSetpoint(80);
	harness.Replay(StatusPoll());   // readySP sent; the controller now asks for the value

	device.QueueAuxToggleWrite(Auxillaries::JandyAuxillaryIds::Aux_1, true);
	device.SetPoolSetpoint(84);     // only the value changes: no second readySP
	BOOST_CHECK_EQUAL(device.DescribeDiagnostics()["pending_command_count"].get<uint32_t>(), 2u);

	harness.Replay(DevReady());
	BOOST_REQUIRE_EQUAL(recorder.acks.size(), 2u);
	BOOST_CHECK_EQUAL(static_cast<int>(recorder.acks[1].first), 0x00);
	BOOST_CHECK_EQUAL(static_cast<int>(recorder.acks[1].second), 84);

	// A further DEV_READY must not be answered with the aux command: the controller would read
	// it as a setpoint value. The command waits for the next CMD_STATUS.
	harness.Replay(DevReady());
	BOOST_REQUIRE_EQUAL(recorder.acks.size(), 3u);
	BOOST_CHECK_EQUAL(static_cast<int>(recorder.acks[2].first), 0x00);
	BOOST_CHECK_EQUAL(static_cast<int>(recorder.acks[2].second), 0x00);

	harness.Replay(StatusPoll());
	BOOST_REQUIRE_EQUAL(recorder.acks.size(), 4u);
	BOOST_CHECK_EQUAL(static_cast<int>(recorder.acks[3].first), static_cast<int>(CMD_TYPE_SET_ON));
}

BOOST_AUTO_TEST_CASE(PollingStopsThenResumes_DropsQueuedWorkAndAcceptsAgain)
{
	ExpirableSerialAdapterDevice device(id, harness.HubLocatorRef(), /*is_emulated=*/true);

	BOOST_REQUIRE(device.SetPoolSetpoint(82) == Capabilities::ActuationResult::Accepted);
	device.FireWatchdogTimeout();
	BOOST_CHECK_EQUAL(device.DescribeDiagnostics()["pending_command_count"].get<uint32_t>(), 0u);
	BOOST_CHECK(device.SetPoolSetpoint(82) == Capabilities::ActuationResult::NotSupported);

	// The master polls again: a status query goes out, not the discarded setpoint.
	harness.Replay(StatusPoll());
	BOOST_REQUIRE_EQUAL(recorder.acks.size(), 1u);
	BOOST_CHECK_EQUAL(static_cast<int>(recorder.acks[0].second), static_cast<int>(CMD_TYPE_QUERY));
	BOOST_CHECK(device.SetPoolSetpoint(82) == Capabilities::ActuationResult::Accepted);
}

//-----------------------------------------------------------------------------
// DEV_READY before the address is claimed
//-----------------------------------------------------------------------------

BOOST_AUTO_TEST_CASE(DevReady_Unsolicited_SuppressesEmulationAndDropsQueuedWork)
{
	SerialAdapterDevice device(id, harness.HubLocatorRef(), /*is_emulated=*/true);
	device.QueueCommand(0x05, 0x0A);

	// A DEV_READY at our address BEFORE we ever answered a poll means a real adapter is
	// already conversing here: go passive, drop the queue, transmit nothing.
	harness.Replay(DevReady());
	BOOST_CHECK(device.IsEmulationSuppressed());
	BOOST_CHECK(!device.IsEmulationActive());
	BOOST_CHECK(recorder.acks.empty());
	BOOST_CHECK_EQUAL(device.DescribeDiagnostics()["pending_command_count"].get<uint32_t>(), 0u);

	// Once suppressed, new commands are refused at the queue.
	device.QueueCommand(0x05, 0x0A);
	BOOST_CHECK_EQUAL(device.DescribeDiagnostics()["pending_command_count"].get<uint32_t>(), 0u);
	device.QueueSetpointWrite_TwoStep(SerialAdapter_SystemTemperatureCommands::POOLSP, 82);
	BOOST_CHECK_EQUAL(device.DescribeDiagnostics()["pending_command_count"].get<uint32_t>(), 0u);

	// ...and the capability surface reports the honest fallback result.
	BOOST_CHECK(device.SetSpaSetpoint(100) == Capabilities::ActuationResult::NotSupported);
	BOOST_CHECK(device.SetCirculationMode(Kernel::CirculationModes::Pool) == Capabilities::ActuationResult::NotSupported);
	BOOST_CHECK(device.SetHeaterMode(Kernel::BodyOfWaterIds::Pool, true) == Capabilities::ActuationResult::NotSupported);
}

BOOST_AUTO_TEST_CASE(DevStatus_WithPresenceGatingDisabled_NeverSuppresses)
{
	harness.DataHub()->PresenceGatingDisabled = true;
	SerialAdapterDevice device(id, harness.HubLocatorRef(), /*is_emulated=*/true);

	// OPMODE = Service, unsolicited -- with the opt-out set it is decoded, not treated as a collision.
	harness.Replay(DevStatus(static_cast<uint8_t>(SerialAdapter_SystemConfigurationStatuses::OPMODE), 0x00, static_cast<uint8_t>(SerialAdapter_SCS_OpModes::Service)));

	BOOST_CHECK(!device.IsEmulationSuppressed());
	BOOST_CHECK(harness.DataHub()->Mode() == Kernel::EquipmentMode::Service);
	// The DevStatus processing ends with a controller update, which transmits when active.
	BOOST_CHECK_EQUAL(recorder.acks.size(), 1u);
}

//-----------------------------------------------------------------------------
// DevStatus field decodes -> DataHub
//-----------------------------------------------------------------------------

BOOST_AUTO_TEST_CASE(DevStatus_Options_RewritesTheCleanerAndSpilloverQueries_AndDropsOptions)
{
	harness.DataHub()->PresenceGatingDisabled = true;
	SerialAdapterDevice device(id, harness.HubLocatorRef(), /*is_emulated=*/true);

	const auto before = device.DescribeDiagnostics()["status_collection_count"].get<uint32_t>();

	// OPTIONS 0x05 = bit 0 (AUX1 drives the cleaner) + bit 2 (AUX3 drives the spa spillover).
	// A multi-bit byte is used deliberately: 0x00 and 0x01 are the only two values that read
	// the same whether the byte is decoded as a bit-mask or collapsed whole into the first
	// flag, so a single-bit stimulus cannot pin down the bit layout. Both relays are then
	// wired to a function, and asking about either by raw relay id errors on a real panel, so
	// both rotation entries must be rewritten to their pump queries.
	harness.Replay(DevStatus(static_cast<uint8_t>(SerialAdapter_SystemConfigurationStatuses::OPTIONS), 0x00, 0x05));

	// Only the OPTIONS entry itself leaves the rotation; the two rewrites replace their
	// entries in place, so the collection shrinks by exactly one.
	BOOST_CHECK_EQUAL(device.DescribeDiagnostics()["status_collection_count"].get<uint32_t>(), before - 1);

	// A second OPTIONS reply must NOT erase whatever now sits at the front of the rotation.
	harness.Replay(DevStatus(static_cast<uint8_t>(SerialAdapter_SystemConfigurationStatuses::OPTIONS), 0x00, 0x05));
	BOOST_CHECK_EQUAL(device.DescribeDiagnostics()["status_collection_count"].get<uint32_t>(), before - 1);

	// Sweep the whole rotation: AUX1 is polled as CLEANR and AUX3 as SPILLOVER, and neither is
	// ever asked for by its raw aux id.
	for (int i = 0; i < 60; ++i)
	{
		harness.Replay(StatusPoll());
	}

	bool saw_cleaner = false;
	bool saw_spillover = false;
	for (const auto& [type, data] : recorder.acks)
	{
		// {0x10, 0x05} is the SALT query, not a cleaner query, and salt is never polled.
		BOOST_CHECK(!((type == static_cast<uint8_t>(SerialAdapter_SystemConfigurationStatuses::SALT)) && (data == CMD_TYPE_QUERY)));

		if ((type == 0x00) && (data == static_cast<uint8_t>(SerialAdapter_SystemPumpCommands::CLEANR))) { saw_cleaner = true; }
		if ((type == 0x00) && (data == static_cast<uint8_t>(SerialAdapter_SystemPumpCommands::SPILLOVER))) { saw_spillover = true; }
		if (type == 0x00)
		{
			BOOST_CHECK(data != static_cast<uint8_t>(AUX_ID_OFFSET + 1));   // Aux1 never asked raw
			BOOST_CHECK(data != static_cast<uint8_t>(AUX_ID_OFFSET + 3));   // Aux3 never asked raw
		}
	}
	BOOST_CHECK(saw_cleaner);
	BOOST_CHECK(saw_spillover);
}

BOOST_AUTO_TEST_CASE(DevStatus_CelsiusTemperaturesAndSetpoints_PopulateDataHub)
{
	SerialAdapterDevice device(id, harness.HubLocatorRef(), /*is_emulated=*/false);
	auto data_hub = harness.DataHub();

	harness.Replay(TempStatus(SerialAdapter_SystemTemperatureCommands::UNITS, 0x01));   // Celsius
	BOOST_REQUIRE(data_hub->SystemTemperatureUnits() == Kernel::TemperatureUnits::Celsius);

	harness.Replay(TempStatus(SerialAdapter_SystemTemperatureCommands::POOLSP, 28));
	harness.Replay(TempStatus(SerialAdapter_SystemTemperatureCommands::POOLSP2, 26));
	harness.Replay(TempStatus(SerialAdapter_SystemTemperatureCommands::POOLHT2, 0x01));
	harness.Replay(TempStatus(SerialAdapter_SystemTemperatureCommands::SPASP, 38));
	harness.Replay(TempStatus(SerialAdapter_SystemTemperatureCommands::AIRTMP, 24));
	harness.Replay(TempStatus(SerialAdapter_SystemTemperatureCommands::POOLTMP, 27));
	harness.Replay(TempStatus(SerialAdapter_SystemTemperatureCommands::SPATMP, 36));
	harness.Replay(TempStatus(SerialAdapter_SystemTemperatureCommands::SOLTMP, 30));   // decoded, not surfaced

	BOOST_REQUIRE(data_hub->PoolTempSetpoint().has_value());
	BOOST_CHECK_CLOSE(data_hub->PoolTempSetpoint()->InCelsius().value(), 28.0, 0.01);
	BOOST_REQUIRE(data_hub->PoolTempSetpoint2().has_value());
	BOOST_CHECK_CLOSE(data_hub->PoolTempSetpoint2()->InCelsius().value(), 26.0, 0.01);
	BOOST_REQUIRE(data_hub->PoolHeater2Enabled().has_value());
	BOOST_CHECK(data_hub->PoolHeater2Enabled().value());
	BOOST_REQUIRE(data_hub->SpaTempSetpoint().has_value());
	BOOST_CHECK_CLOSE(data_hub->SpaTempSetpoint()->InCelsius().value(), 38.0, 0.01);
	BOOST_REQUIRE(data_hub->AirTemp().has_value());
	BOOST_CHECK_CLOSE(data_hub->AirTemp()->InCelsius().value(), 24.0, 0.01);
	BOOST_REQUIRE(data_hub->PoolTemp().has_value());
	BOOST_CHECK_CLOSE(data_hub->PoolTemp()->InCelsius().value(), 27.0, 0.01);
	BOOST_REQUIRE(data_hub->SpaTemp().has_value());
	BOOST_CHECK_CLOSE(data_hub->SpaTemp()->InCelsius().value(), 36.0, 0.01);

	// A raw 0 means "sensor not available" and must not overwrite the last real reading.
	harness.Replay(TempStatus(SerialAdapter_SystemTemperatureCommands::AIRTMP, 0));
	harness.Replay(TempStatus(SerialAdapter_SystemTemperatureCommands::POOLTMP, 0));
	harness.Replay(TempStatus(SerialAdapter_SystemTemperatureCommands::SPATMP, 0));
	BOOST_CHECK_CLOSE(data_hub->AirTemp()->InCelsius().value(), 24.0, 0.01);
	BOOST_CHECK_CLOSE(data_hub->PoolTemp()->InCelsius().value(), 27.0, 0.01);
	BOOST_CHECK_CLOSE(data_hub->SpaTemp()->InCelsius().value(), 36.0, 0.01);

	// POOLHT2 = 0 -> maintenance heating disabled.
	harness.Replay(TempStatus(SerialAdapter_SystemTemperatureCommands::POOLHT2, 0x00));
	BOOST_CHECK(!data_hub->PoolHeater2Enabled().value());
}

BOOST_AUTO_TEST_CASE(DevStatus_FahrenheitUnits_ConvertRawDegreesAsFahrenheit)
{
	SerialAdapterDevice device(id, harness.HubLocatorRef(), /*is_emulated=*/false);
	auto data_hub = harness.DataHub();

	harness.Replay(TempStatus(SerialAdapter_SystemTemperatureCommands::UNITS, 0x00));   // Fahrenheit
	BOOST_REQUIRE(data_hub->SystemTemperatureUnits() == Kernel::TemperatureUnits::Fahrenheit);

	harness.Replay(TempStatus(SerialAdapter_SystemTemperatureCommands::POOLTMP, 80));
	harness.Replay(TempStatus(SerialAdapter_SystemTemperatureCommands::POOLSP, 84));

	BOOST_REQUIRE(data_hub->PoolTemp().has_value());
	BOOST_CHECK_CLOSE(data_hub->PoolTemp()->InFahrenheit().value(), 80.0, 0.01);
	BOOST_REQUIRE(data_hub->PoolTempSetpoint().has_value());
	BOOST_CHECK_CLOSE(data_hub->PoolTempSetpoint()->InFahrenheit().value(), 84.0, 0.01);
}

BOOST_AUTO_TEST_CASE(DevStatus_ModelOpModeAndBattery_AreDecoded)
{
	SerialAdapterDevice device(id, harness.HubLocatorRef(), /*is_emulated=*/false);
	auto data_hub = harness.DataHub();

	harness.Replay(DevStatus(static_cast<uint8_t>(SerialAdapter_SystemConfigurationStatuses::MODEL), 0x12, 0x34));
	BOOST_CHECK_EQUAL(data_hub->EquipmentVersions.Get("Model"), std::string("0x1234"));
	BOOST_CHECK_EQUAL(data_hub->EquipmentVersions.Get("Type"), std::string());

	// 6520 is an RS-8 Combo. It does not replace a model that is already known.
	harness.Replay(DevStatus(static_cast<uint8_t>(SerialAdapter_SystemConfigurationStatuses::MODEL), 0x19, 0x78));
	BOOST_CHECK_EQUAL(data_hub->EquipmentVersions.Get("Type"), std::string("RS-8 Combo"));
	BOOST_CHECK_EQUAL(data_hub->EquipmentVersions.Get("Model"), std::string("0x1234"));

	harness.Replay(DevStatus(static_cast<uint8_t>(SerialAdapter_SystemConfigurationStatuses::OPMODE), 0x00, static_cast<uint8_t>(SerialAdapter_SCS_OpModes::Timeout)));
	BOOST_CHECK(data_hub->Mode() == Kernel::EquipmentMode::TimeOut);

	harness.Replay(DevStatus(static_cast<uint8_t>(SerialAdapter_SystemConfigurationStatuses::OPMODE), 0x00, static_cast<uint8_t>(SerialAdapter_SCS_OpModes::Auto)));
	BOOST_CHECK(data_hub->Mode() == Kernel::EquipmentMode::Normal);

	// VBAT is decoded by the message (low flag + voltage) and consumed as a no-op; must not throw.
	BOOST_CHECK_NO_THROW(harness.Replay(DevStatus(static_cast<uint8_t>(SerialAdapter_SystemConfigurationStatuses::VBAT), 0x05, 0x2C)));
	BOOST_CHECK(device.DescribeDiagnostics()["is_running"].get<bool>());
}

//-----------------------------------------------------------------------------
// ActuateDevice: pump / cleaner / spillover / spa mappings and toggle resolution
//-----------------------------------------------------------------------------

BOOST_AUTO_TEST_CASE(ActuateDevice_FilterPumpByTypeAndLabel_QueuesPumpCommand)
{
	SerialAdapterDevice device(id, harness.HubLocatorRef(), /*is_emulated=*/true);
	auto pump = MakeTypedDevice(Traits::AuxillaryTypes::Pump, "Filter Pump");

	BOOST_REQUIRE(device.ActuateDevice(pump, Capabilities::ActuationAction::On) == Capabilities::ActuationResult::Accepted);
	harness.Replay(StatusPoll());
	BOOST_REQUIRE_EQUAL(recorder.acks.size(), 1u);
	BOOST_CHECK_EQUAL(static_cast<int>(recorder.acks[0].first), static_cast<int>(CMD_TYPE_SET_ON));
	BOOST_CHECK_EQUAL(static_cast<int>(recorder.acks[0].second), static_cast<int>(SerialAdapter_SystemPumpCommands::PUMP));

	// An explicit Off maps to the SetOff state byte.
	BOOST_REQUIRE(device.ActuateDevice(pump, Capabilities::ActuationAction::Off) == Capabilities::ActuationResult::Accepted);
	harness.Replay(StatusPoll());
	BOOST_REQUIRE_EQUAL(recorder.acks.size(), 2u);
	BOOST_CHECK_EQUAL(static_cast<int>(recorder.acks[1].first), static_cast<int>(CMD_TYPE_SET_OFF));
	BOOST_CHECK_EQUAL(static_cast<int>(recorder.acks[1].second), static_cast<int>(SerialAdapter_SystemPumpCommands::PUMP));
}

BOOST_AUTO_TEST_CASE(ActuateDevice_PumpToggle_UsesRunningStatusToPickSetOff)
{
	SerialAdapterDevice device(id, harness.HubLocatorRef(), /*is_emulated=*/true);
	auto pump = MakeTypedDevice(Traits::AuxillaryTypes::Pump, "Booster Pump");
	pump->AuxillaryTraits.Set(Traits::PumpStatusTrait{}, Kernel::PumpStatuses::Running);

	BOOST_REQUIRE(device.ActuateDevice(pump, Capabilities::ActuationAction::Toggle) == Capabilities::ActuationResult::Accepted);
	harness.Replay(StatusPoll());
	BOOST_REQUIRE_EQUAL(recorder.acks.size(), 1u);
	BOOST_CHECK_EQUAL(static_cast<int>(recorder.acks[0].first), static_cast<int>(CMD_TYPE_SET_OFF));

	// Not running -> toggle means SetOn.
	pump->AuxillaryTraits.Set(Traits::PumpStatusTrait{}, Kernel::PumpStatuses::Off);
	BOOST_REQUIRE(device.ActuateDevice(pump, Capabilities::ActuationAction::Toggle) == Capabilities::ActuationResult::Accepted);
	harness.Replay(StatusPoll());
	BOOST_REQUIRE_EQUAL(recorder.acks.size(), 2u);
	BOOST_CHECK_EQUAL(static_cast<int>(recorder.acks[1].first), static_cast<int>(CMD_TYPE_SET_ON));
}

BOOST_AUTO_TEST_CASE(ActuateDevice_CleanerAndSpillover_MapToTheirPumpCommands)
{
	SerialAdapterDevice device(id, harness.HubLocatorRef(), /*is_emulated=*/true);

	auto cleaner = MakeTypedDevice(Traits::AuxillaryTypes::Cleaner, "Cleaner");
	BOOST_REQUIRE(device.ActuateDevice(cleaner, Capabilities::ActuationAction::On) == Capabilities::ActuationResult::Accepted);
	harness.Replay(StatusPoll());
	BOOST_REQUIRE_EQUAL(recorder.acks.size(), 1u);
	BOOST_CHECK_EQUAL(static_cast<int>(recorder.acks[0].second), static_cast<int>(SerialAdapter_SystemPumpCommands::CLEANR));

	auto spillover = MakeTypedDevice(Traits::AuxillaryTypes::Spillover, "Spillover");
	spillover->AuxillaryTraits.Set(Traits::AuxillaryStatusTrait{}, Kernel::AuxillaryStatuses::On);
	// Toggle on an already-ON spillover resolves to SetOff.
	BOOST_REQUIRE(device.ActuateDevice(spillover, Capabilities::ActuationAction::Toggle) == Capabilities::ActuationResult::Accepted);
	harness.Replay(StatusPoll());
	BOOST_REQUIRE_EQUAL(recorder.acks.size(), 2u);
	BOOST_CHECK_EQUAL(static_cast<int>(recorder.acks[1].first), static_cast<int>(CMD_TYPE_SET_OFF));
	BOOST_CHECK_EQUAL(static_cast<int>(recorder.acks[1].second), static_cast<int>(SerialAdapter_SystemPumpCommands::SPILLOVER));
}

BOOST_AUTO_TEST_CASE(ActuateDevice_SpaByLabel_MapsToSpaCommand_OtherwiseMappingFailed)
{
	SerialAdapterDevice device(id, harness.HubLocatorRef(), /*is_emulated=*/true);

	auto spa = MakeTypedDevice(Traits::AuxillaryTypes::Sprinkler, "Spa Jets");
	BOOST_REQUIRE(device.ActuateDevice(spa, Capabilities::ActuationAction::On) == Capabilities::ActuationResult::Accepted);
	harness.Replay(StatusPoll());
	BOOST_REQUIRE_EQUAL(recorder.acks.size(), 1u);
	BOOST_CHECK_EQUAL(static_cast<int>(recorder.acks[0].second), static_cast<int>(SerialAdapter_SystemPumpCommands::SPA));

	// A pump whose label is neither Filter/Pump nor Spa cannot be mapped.
	auto booster = MakeTypedDevice(Traits::AuxillaryTypes::Pump, "Booster");
	BOOST_CHECK(device.ActuateDevice(booster, Capabilities::ActuationAction::On) == Capabilities::ActuationResult::MappingFailed);

	// A typed device with no label at all falls through the same way.
	auto unlabelled = std::make_shared<Kernel::AuxillaryDevice>();
	unlabelled->AuxillaryTraits.Set(Traits::AuxillaryTypeTrait{}, Traits::AuxillaryTypes::Light);
	BOOST_CHECK(device.ActuateDevice(unlabelled, Capabilities::ActuationAction::Toggle) == Capabilities::ActuationResult::MappingFailed);
}

BOOST_AUTO_TEST_CASE(ActuateDevice_HardwareAuxToggle_WhenOn_EmitsSetDevOff)
{
	SerialAdapterDevice device(id, harness.HubLocatorRef(), /*is_emulated=*/true);

	auto aux = MakeTypedDevice(Traits::AuxillaryTypes::Auxillary, "Pool Light");
	aux->AuxillaryTraits.Set(Aux::JandyAuxillaryId{}, Aux::JandyAuxillaryIds::Aux_5);
	aux->AuxillaryTraits.Set(Traits::AuxillaryStatusTrait{}, Kernel::AuxillaryStatuses::On);

	BOOST_REQUIRE(device.ActuateDevice(aux, Capabilities::ActuationAction::Toggle) == Capabilities::ActuationResult::Accepted);
	harness.Replay(StatusPoll());
	BOOST_REQUIRE_EQUAL(recorder.acks.size(), 1u);
	BOOST_CHECK_EQUAL(static_cast<int>(recorder.acks[0].first), static_cast<int>(CMD_TYPE_SET_OFF));
	BOOST_CHECK_EQUAL(static_cast<int>(recorder.acks[0].second), static_cast<int>(AUX_ID_OFFSET + 5));

	// Explicit Off on a hardware aux also emits the setDev OFF frame.
	BOOST_REQUIRE(device.ActuateDevice(aux, Capabilities::ActuationAction::Off) == Capabilities::ActuationResult::Accepted);
	harness.Replay(StatusPoll());
	BOOST_REQUIRE_EQUAL(recorder.acks.size(), 2u);
	BOOST_CHECK_EQUAL(static_cast<int>(recorder.acks[1].first), static_cast<int>(CMD_TYPE_SET_OFF));
}

//-----------------------------------------------------------------------------
// Heater / circulation / setpoint capability edges
//-----------------------------------------------------------------------------

BOOST_AUTO_TEST_CASE(SetHeaterMode_Disable_EmitsSetDevOffForHeaterCode)
{
	SerialAdapterDevice device(id, harness.HubLocatorRef(), /*is_emulated=*/true);

	BOOST_REQUIRE(device.SetHeaterMode(Kernel::BodyOfWaterIds::Spa, false) == Capabilities::ActuationResult::Accepted);
	harness.Replay(StatusPoll());
	BOOST_REQUIRE_EQUAL(recorder.acks.size(), 1u);
	BOOST_CHECK_EQUAL(static_cast<int>(recorder.acks[0].first), static_cast<int>(CMD_TYPE_SET_OFF));
	BOOST_CHECK_EQUAL(static_cast<int>(recorder.acks[0].second), static_cast<int>(SerialAdapter_SystemTemperatureCommands::SPAHT));
}

BOOST_AUTO_TEST_CASE(SetCirculationMode_UnknownEnumerator_IsInvalidValue)
{
	SerialAdapterDevice device(id, harness.HubLocatorRef(), /*is_emulated=*/true);

	const auto bogus = static_cast<Kernel::CirculationModes>(250);
	BOOST_CHECK(device.SetCirculationMode(bogus) == Capabilities::ActuationResult::InvalidValue);
	BOOST_CHECK_EQUAL(device.DescribeDiagnostics()["pending_command_count"].get<uint32_t>(), 0u);
}

BOOST_AUTO_TEST_CASE(SetSpaSetpoint_Emulated_QueuesReadySpThenSetSp)
{
	SerialAdapterDevice device(id, harness.HubLocatorRef(), /*is_emulated=*/true);

	BOOST_REQUIRE(device.SetSpaSetpoint(38) == Capabilities::ActuationResult::Accepted);
	BOOST_CHECK_EQUAL(device.DescribeDiagnostics()["pending_command_count"].get<uint32_t>(), 2u);

	// Both steps drain in order across two CMD_STATUS polls.
	harness.Replay(StatusPoll());
	harness.Replay(StatusPoll());
	BOOST_REQUIRE_EQUAL(recorder.acks.size(), 2u);
	BOOST_CHECK_EQUAL(static_cast<int>(recorder.acks[0].first), static_cast<int>(SerialAdapter_SystemTemperatureCommands::SPASP));
	BOOST_CHECK_EQUAL(static_cast<int>(recorder.acks[0].second), static_cast<int>(CMD_TYPE_READY_SP));
	BOOST_CHECK_EQUAL(static_cast<int>(recorder.acks[1].first), 0x00);
	BOOST_CHECK_EQUAL(static_cast<int>(recorder.acks[1].second), 38);
}

BOOST_AUTO_TEST_CASE(SetSpaSetpoint_Passive_IsNotSupported)
{
	SerialAdapterDevice device(id, harness.HubLocatorRef(), /*is_emulated=*/false);
	BOOST_CHECK(device.SetSpaSetpoint(38) == Capabilities::ActuationResult::NotSupported);
	BOOST_CHECK(device.SetPoolSetpoint(30) == Capabilities::ActuationResult::NotSupported);
}

//-----------------------------------------------------------------------------
// Diagnostics
//-----------------------------------------------------------------------------

BOOST_AUTO_TEST_CASE(DescribeDiagnostics_ReportsQueueAndEmulationState)
{
	SerialAdapterDevice device(id, harness.HubLocatorRef(), /*is_emulated=*/true);

	auto j = device.DescribeDiagnostics();
	BOOST_CHECK_EQUAL(j["device_type"].get<std::string>(), std::string("SerialAdapter"));
	BOOST_CHECK_EQUAL(j["device_id"].get<std::string>(), std::string("0x48"));
	BOOST_CHECK_GT(j["status_collection_count"].get<uint32_t>(), 0u);
	BOOST_CHECK(!j["status_message_received"].get<bool>());
	BOOST_CHECK(!j["has_pending_command"].get<bool>());
	BOOST_CHECK_EQUAL(j["pending_command_count"].get<uint32_t>(), 0u);
	BOOST_CHECK(j["is_emulated"].get<bool>());
	BOOST_CHECK(!j["emulation_suppressed"].get<bool>());
	BOOST_CHECK(j["is_running"].get<bool>());
	BOOST_CHECK(j["recent_commands"].is_array());

	device.QueueAuxToggleWrite(Aux::JandyAuxillaryIds::Aux_2, true);
	device.SuppressEmulation();

	j = device.DescribeDiagnostics();
	BOOST_CHECK(j["has_pending_command"].get<bool>());
	BOOST_CHECK_EQUAL(j["pending_command_count"].get<uint32_t>(), 1u);
	BOOST_CHECK(j["emulation_suppressed"].get<bool>());
}

BOOST_AUTO_TEST_CASE(ActuateDevice_HeaterAndSpaPump_SendNothing)
{
	// "Spa Heat" used to match the word "Spa" and drive spa mode; "Spa Pump" drove the filter pump.
	SerialAdapterDevice device(id, harness.HubLocatorRef(), true);
	for (const auto& [type, label] : { std::pair{ Traits::AuxillaryTypes::Heater, "Spa Heat" }, std::pair{ Traits::AuxillaryTypes::Heater, "Pool Heat" }, std::pair{ Traits::AuxillaryTypes::Pump, "Spa Pump" } })
	{
		BOOST_CHECK(device.ActuateDevice(MakeTypedDevice(type, label), Capabilities::ActuationAction::Off) == Capabilities::ActuationResult::MappingFailed);
	}

	harness.Replay(StatusPoll());
	for (const auto& ack : recorder.acks)
	{
		BOOST_CHECK_NE(static_cast<int>(ack.second), static_cast<int>(SerialAdapter_SystemPumpCommands::SPA));
		BOOST_CHECK_NE(static_cast<int>(ack.second), static_cast<int>(SerialAdapter_SystemPumpCommands::PUMP));
	}
}

// The manual of the Serial Adapter lists the SPA command for "dual equipment" models.
BOOST_AUTO_TEST_CASE(ActuateDevice_SpaPumpOfSeparateEquipment_SendsSpa)
{
	SerialAdapterDevice device(id, harness.HubLocatorRef(), true);
	const auto pool_pump = MakeTypedDevice(Traits::AuxillaryTypes::Pump, "Pool Pump");
	const auto spa_pump = MakeTypedDevice(Traits::AuxillaryTypes::Pump, "Spa Pump");
	harness.DataHub()->Devices.Add(pool_pump);
	harness.DataHub()->Devices.Add(spa_pump);
	harness.DataHub()->ApplyPoolConfiguration(Kernel::PoolConfigurations::DualBody_DualEquipment);

	const auto sent = [this](SerialAdapter_SystemPumpCommands command)
	{
		for (int i = 0; i < 3; ++i) { harness.Replay(StatusPoll()); }
		const bool found = std::ranges::any_of(recorder.acks, [command](const auto& ack) { return (CMD_TYPE_SET_ON == ack.first) && (static_cast<uint8_t>(command) == ack.second); });
		recorder.acks.clear();
		return found;
	};

	BOOST_REQUIRE(device.ActuateDevice(spa_pump, Capabilities::ActuationAction::On) == Capabilities::ActuationResult::Accepted);
	BOOST_CHECK(sent(SerialAdapter_SystemPumpCommands::SPA));
	BOOST_REQUIRE(device.ActuateDevice(pool_pump, Capabilities::ActuationAction::On) == Capabilities::ActuationResult::Accepted);
	BOOST_CHECK(sent(SerialAdapter_SystemPumpCommands::PUMP));
}

BOOST_AUTO_TEST_CASE(SetCirculationMode_SpilloverToPool_TurnsSpilloverOff)
{
	SerialAdapterDevice device(id, harness.HubLocatorRef(), true);
	device.SetCirculationMode(Kernel::CirculationModes::Spillover);
	for (int i = 0; i < 3; ++i) { harness.Replay(StatusPoll()); }
	recorder.acks.clear();
	device.SetCirculationMode(Kernel::CirculationModes::Pool);
	for (int i = 0; i < 3; ++i) { harness.Replay(StatusPoll()); }
	bool off = false;
	for (const auto& a : recorder.acks) { off = off || (a.first == CMD_TYPE_SET_OFF && a.second == static_cast<uint8_t>(SerialAdapter_SystemPumpCommands::SPILLOVER)); }
	BOOST_CHECK(off);
}

BOOST_AUTO_TEST_SUITE_END()
