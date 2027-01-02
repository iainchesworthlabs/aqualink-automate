#include <chrono>
#include <cstdint>
#include <initializer_list>
#include <memory>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include <boost/test/unit_test.hpp>
#include <nlohmann/json.hpp>

#include "http/json/json_data_hub.h"
#include "jandy/devices/heater_device.h"
#include "devices/capabilities/restartable.h"
#include "jandy/devices/jandy_device_id.h"
#include "jandy/devices/jandy_device_types.h"
#include "jandy/messages/jandy_message_ids.h"
#include "jandy/messages/heater/heater_message_request.h"
#include "jandy/messages/heater/heater_message_status.h"
#include "jandy/utility/jandy_null_handler.h"
#include "kernel/auxillary_devices/auxillary_device.h"
#include "kernel/auxillary_traits/auxillary_traits_types.h"
#include "kernel/hub_events/data_hub_config_event.h"

#include "support/unit_test_mockreplayharness.h"
#include "support/unit_test_protocolmessagebuilder.h"

using namespace AqualinkAutomate;
using namespace AqualinkAutomate::Devices;
using namespace AqualinkAutomate::Kernel::AuxillaryTraitsTypes;
using Kernel::HeaterFaults;

//=============================================================================
// Jandy heater device-handler tests.
//
// The master addresses a request to a heater, and the heater's reply is addressed to
// the MASTER (0x00), so the reply does not name its sender. These tests replay the
// frames as they appear on the bus.
//
// Payloads (docs/alwin32/heaters.md, docs/alwin32/aquatemp-wtrmatic.md):
//   Heater_Request: mode, pool setpoint, spa setpoint, water temp.
//   Heater_Status : state bits, temperature (LX only, else 0), fault bits.
//=============================================================================

namespace
{
	constexpr uint8_t MASTER = 0x00;
	constexpr uint8_t LX_HEATER = 0x38;
	constexpr uint8_t LXI_HEATER = 0x68;
	constexpr uint8_t HEAT_PUMP = 0x70;

	constexpr uint8_t RUNNING = 0x08;

	// Pins Now() to the epoch so PollAll() (real clock) always finds the deadline
	// past and fires the device's real WatchdogTimeoutOccurred().
	struct TestHeaterDevice : public HeaterDevice
	{
		using HeaterDevice::HeaterDevice;
		std::chrono::steady_clock::time_point Now() const override
		{
			return std::chrono::steady_clock::time_point{};
		}
		// The base ctor arms the watchdog before this override is live, so re-kick once
		// the override is active to move the deadline back to the epoch.
		void RearmAtEpoch() { Kick(); }
	};

	struct HeaterFixture
	{
		std::shared_ptr<JandyDeviceType> IdOf(uint8_t address) const
		{
			return std::make_shared<JandyDeviceType>(JandyDeviceId(address));
		}

		void Request(uint8_t heater, uint8_t mode = 0x19)
		{
			Harness.Replay(Test::MessageBuilder::CreateValidChecksummedMessage(
				heater, static_cast<uint8_t>(Messages::JandyMessageIds::Heater_Request), { mode, 90, 104, 85 }));
		}

		void Reply(uint8_t state, uint8_t faults)
		{
			auto frame = Test::MessageBuilder::CreateValidChecksummedMessage(
				MASTER, static_cast<uint8_t>(Messages::JandyMessageIds::Heater_Status), { state, 0x00, faults });
			// A data byte of 0x10 is sent as 10 00, as on the bus.
			Utility::JandyPacket_NullCharHandler_Serialization(frame);
			Harness.Replay(frame);
		}

		std::shared_ptr<Kernel::AuxillaryDevice> AddPanelHeater(const std::string& label)
		{
			auto heater = std::make_shared<Kernel::AuxillaryDevice>();
			heater->AuxillaryTraits.Set(AuxillaryTypeTrait{}, AuxillaryTypes::Heater);
			heater->AuxillaryTraits.Set(LabelTrait{}, label);
			heater->AuxillaryTraits.Set(HeaterStatusTrait{}, Kernel::HeaterStatuses::Enabled);
			Harness.DataHub()->Devices.Add(heater);
			return heater;
		}

		Test::MockReplayHarness Harness;
	};
}

BOOST_FIXTURE_TEST_SUITE(HeaterDevice_TestSuite, HeaterFixture)

BOOST_AUTO_TEST_CASE(Construction_NoReport)
{
	HeaterDevice device(IdOf(LXI_HEATER), Harness.HubLocatorRef());

	BOOST_CHECK(device.OperatingMode().first == Messages::HeaterOperatingModes::Unknown);
	BOOST_CHECK_EQUAL(device.PoolSetpoint().first, static_cast<uint8_t>(0));
	BOOST_CHECK(!device.Report().has_value());
}

BOOST_AUTO_TEST_CASE(Replay_RequestFrame_DecodesModeSetpointsAndTemp)
{
	HeaterDevice device(IdOf(LXI_HEATER), Harness.HubLocatorRef());

	Request(LXI_HEATER);

	BOOST_TEST(Harness.StatisticsHub()->MessageErrors.ChecksumFailures == 0u);
	BOOST_CHECK(device.OperatingMode().first == Messages::HeaterOperatingModes::HeatingPool);
	BOOST_CHECK_EQUAL(device.PoolSetpoint().first, static_cast<uint8_t>(90));
	BOOST_CHECK_EQUAL(device.SpaSetpoint().first, static_cast<uint8_t>(104));
	BOOST_CHECK_EQUAL(device.WaterTemperature().first, static_cast<uint8_t>(85));
}

// Regression: the reply is addressed to the master, and was dropped by a filter on the
// heater's own address.
BOOST_AUTO_TEST_CASE(Replay_ReplyToMaster_IsDecoded)
{
	HeaterDevice device(IdOf(LXI_HEATER), Harness.HubLocatorRef());

	Request(LXI_HEATER);
	Reply(RUNNING, 0x00);

	BOOST_REQUIRE(device.Report().has_value());
	BOOST_CHECK(device.Report()->IsRunning);
	BOOST_CHECK(device.Report()->Faults.empty());
}

BOOST_AUTO_TEST_CASE(Replay_ReplyBelongsToTheHeaterLastAddressed)
{
	HeaterDevice silent(IdOf(LX_HEATER), Harness.HubLocatorRef());
	HeaterDevice answering(IdOf(LXI_HEATER), Harness.HubLocatorRef());

	// The panel addresses both; only the second one exists.
	Request(LX_HEATER);
	Request(LXI_HEATER);
	Reply(RUNNING, 0x00);
	BOOST_CHECK(!silent.Report().has_value());
	BOOST_CHECK(answering.Report().has_value());

	// One reply per request: a stray second one is not attributed to anyone.
	Reply(0x00, 0x10);
	BOOST_CHECK(answering.Report()->IsRunning);
	BOOST_CHECK(answering.Report()->Faults.empty());
}

// The same fault bits mean different things on each class of heater, and several can be
// set at once.
BOOST_AUTO_TEST_CASE(Replay_FaultBits_AreDecodedPerHeaterClass)
{
	const std::vector<std::pair<uint8_t, std::set<HeaterFaults>>> expectations
	{
		{ LX_HEATER,  { HeaterFaults::HighLimit, HeaterFaults::AirFlowSwitch, HeaterFaults::Unknown } },
		{ LXI_HEATER, { HeaterFaults::WaterSensorOpen, HeaterFaults::FieldInterlock, HeaterFaults::HighLimit } },
		{ HEAT_PUMP,  { HeaterFaults::WaterSensorOpen, HeaterFaults::LowRefrigerantPressure, HeaterFaults::HighRefrigerantPressure } },
	};

	for (const auto& [address, faults] : expectations)
	{
		HeaterDevice device(IdOf(address), Harness.HubLocatorRef());

		Request(address);
		Reply(0x00, 0x02 | 0x08 | 0x10);

		BOOST_REQUIRE(device.Report().has_value());
		BOOST_CHECK(!device.Report()->IsRunning);
		BOOST_CHECK_EQUAL(device.DescribeReadings()["heating"].get<bool>(), false);
		BOOST_CHECK_EQUAL(device.DescribeReadings()["faults"].size(), faults.size());
		BOOST_CHECK_MESSAGE(device.Report()->Faults == faults, "wrong faults for heater " << static_cast<int>(address));
	}
}

BOOST_AUTO_TEST_CASE(Replay_OfflineStateBit_IsAFaultOnEachHeater)
{
	HeaterDevice lx(IdOf(LX_HEATER), Harness.HubLocatorRef());
	HeaterDevice lxi(IdOf(LXI_HEATER), Harness.HubLocatorRef());
	HeaterDevice pump(IdOf(HEAT_PUMP), Harness.HubLocatorRef());

	Request(LX_HEATER);
	Reply(0x10, 0x00);
	Request(LXI_HEATER);
	Reply(0x10, 0x00);

	// 0x40 is the J4 jumper of the heat pump.
	Request(HEAT_PUMP);
	Reply(0x50, 0x00);

	const std::set<HeaterFaults> offline{ HeaterFaults::Offline };
	BOOST_CHECK(lx.Report()->Faults == offline);
	BOOST_CHECK(lxi.Report()->Faults == offline);
	BOOST_CHECK(pump.Report()->Faults == offline);
}

// From logs of the AqualinkD project: 0x40 idle, 0x48 heating, 0x68 cooling.
BOOST_AUTO_TEST_CASE(Replay_CoolingStateBit_CountsForTheHeatPumpOnly)
{
	const auto chiller = AddPanelHeater("Chiller");
	HeaterDevice pump(IdOf(HEAT_PUMP), Harness.HubLocatorRef());

	Request(HEAT_PUMP);
	Reply(0x68, 0x00);
	BOOST_CHECK(pump.Report()->IsRunning);
	BOOST_CHECK(pump.Report()->IsCooling);
	BOOST_CHECK_EQUAL(nlohmann::json(*chiller).at("heater_cooling").get<bool>(), true);

	Request(HEAT_PUMP);
	Reply(0x48, 0x00);
	BOOST_CHECK(pump.Report()->IsRunning);
	BOOST_CHECK(!pump.Report()->IsCooling);

	Request(HEAT_PUMP);
	Reply(0x40, 0x00);
	BOOST_CHECK(!pump.Report()->IsRunning);
	BOOST_CHECK_EQUAL(nlohmann::json(*chiller).at("heater_cooling").get<bool>(), false);

	HeaterDevice gas(IdOf(LXI_HEATER), Harness.HubLocatorRef());
	Request(LXI_HEATER);
	Reply(0x28, 0x00);
	BOOST_CHECK(!gas.Report()->IsCooling);
}

BOOST_AUTO_TEST_CASE(Report_GoesToTheEntriesTheHeaterServes)
{
	const auto pool = AddPanelHeater("Pool Heat");
	const auto spa = AddPanelHeater("Spa Heat");
	const auto solar = AddPanelHeater("Solar Heat");
	const auto heat_pump = AddPanelHeater("Heat Pump");

	HeaterDevice gas(IdOf(LXI_HEATER), Harness.HubLocatorRef());
	Request(LXI_HEATER);
	Reply(RUNNING, 0x10);

	const auto faults_of = [](const std::shared_ptr<Kernel::AuxillaryDevice>& heater) { return nlohmann::json(*heater).value("heater_faults", nlohmann::json("absent")).dump(); };
	BOOST_CHECK_EQUAL(faults_of(pool), R"(["HighLimit"])");
	BOOST_CHECK_EQUAL(faults_of(spa), R"(["HighLimit"])");
	BOOST_CHECK_EQUAL(faults_of(solar), R"("absent")");
	BOOST_CHECK_EQUAL(faults_of(heat_pump), R"("absent")");
	BOOST_CHECK_EQUAL(nlohmann::json(*pool).at("heater_running").get<bool>(), true);

	HeaterDevice pump(IdOf(HEAT_PUMP), Harness.HubLocatorRef());
	BOOST_CHECK(pump.IsHeatPump());
	BOOST_CHECK(!gas.IsHeatPump());
	Request(HEAT_PUMP);
	Reply(0x00, 0x00);
	BOOST_CHECK_EQUAL(faults_of(heat_pump), "[]");
	BOOST_CHECK_EQUAL(faults_of(pool), R"(["HighLimit"])");
}

// One heater serves both bodies of water. The request says which one it heats.
BOOST_AUTO_TEST_CASE(Report_RunningIsForTheBodyThatThePanelAskedFor)
{
	const auto pool = AddPanelHeater("Pool Heat");
	const auto spa = AddPanelHeater("Spa Heat");
	HeaterDevice gas(IdOf(LXI_HEATER), Harness.HubLocatorRef());

	const auto running = [](const std::shared_ptr<Kernel::AuxillaryDevice>& heater) { return nlohmann::json(*heater).at("heater_running").get<bool>(); };

	Request(LXI_HEATER, 0x1A);
	Reply(RUNNING, 0x10);
	BOOST_CHECK(!running(pool));
	BOOST_CHECK(running(spa));
	BOOST_CHECK_EQUAL(nlohmann::json(*pool).at("heater_faults").dump(), R"(["HighLimit"])");

	Request(LXI_HEATER, 0x19);
	Reply(RUNNING, 0x00);
	BOOST_CHECK(running(pool));
	BOOST_CHECK(!running(spa));

	// The panel asks for no body, but the heater says that it operates.
	Request(LXI_HEATER, 0x00);
	Reply(RUNNING, 0x00);
	BOOST_CHECK(running(pool));
	BOOST_CHECK(running(spa));
}

BOOST_AUTO_TEST_CASE(Report_IsAnnouncedOnlyWhenItChanges)
{
	AddPanelHeater("Pool Heat");
	HeaterDevice device(IdOf(LXI_HEATER), Harness.HubLocatorRef());

	int events = 0;
	Harness.DataHub()->ConfigUpdateSignal.connect([&events](const std::shared_ptr<Kernel::DataHub_ConfigEvent>& event)
	{
		if (Kernel::Hub_EventTypes::HeaterReport == event->Type()) { ++events; }
	});

	for (const uint8_t faults : std::initializer_list<uint8_t>{ 0x00, 0x00, 0x10, 0x10, 0x00 })
	{
		Request(LXI_HEATER);
		Reply(RUNNING, faults);
	}

	BOOST_CHECK_EQUAL(events, 3);
}

// Two heaters on one entry: the entry shows both sets of faults, and one going silent
// leaves the other's in place.
BOOST_AUTO_TEST_CASE(Report_TwoHeatersOnOneEntry_AreCombined)
{
	const auto pool = AddPanelHeater("Pool Heat");
	const auto& hub = Harness.DataHub();

	hub->UpdateHeaterReport(pool, 0x68, Kernel::HeaterReport{ .IsRunning = true, .Faults = { HeaterFaults::HighLimit } });
	hub->UpdateHeaterReport(pool, 0x69, Kernel::HeaterReport{ .IsRunning = false, .Faults = { HeaterFaults::WaterTooHot } });
	BOOST_CHECK_EQUAL(nlohmann::json(*pool).at("heater_faults").dump(), R"(["HighLimit","WaterTooHot"])");

	hub->UpdateHeaterReport(pool, 0x68, std::nullopt);
	BOOST_CHECK_EQUAL(nlohmann::json(*pool).at("heater_faults").dump(), R"(["WaterTooHot"])");
	BOOST_CHECK_EQUAL(nlohmann::json(*pool).at("heater_running").get<bool>(), false);
}

BOOST_AUTO_TEST_CASE(WatchdogTimeout_ReportBecomesUnknown)
{
	const auto pool = AddPanelHeater("Pool Heat");
	TestHeaterDevice device(IdOf(LXI_HEATER), Harness.HubLocatorRef());

	Request(LXI_HEATER);
	Reply(RUNNING, 0x10);
	device.RearmAtEpoch();

	// The panel still asking is not a sign of life.
	Request(LXI_HEATER);
	BOOST_CHECK_NO_THROW(Devices::Capabilities::Restartable::PollAll());

	BOOST_CHECK(!device.Report().has_value());
	BOOST_CHECK(nlohmann::json(*pool).at("heater_running").is_null());
	BOOST_CHECK(nlohmann::json(*pool).at("heater_faults").is_null());
}

BOOST_AUTO_TEST_SUITE_END()
