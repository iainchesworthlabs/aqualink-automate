#include <chrono>
#include <cstdint>
#include <memory>
#include <vector>

#include <boost/test/unit_test.hpp>
#include <nlohmann/json.hpp>

#include "jandy/devices/chemlink_device.h"
#include "devices/capabilities/restartable.h"
#include "jandy/devices/jandy_device_id.h"
#include "jandy/devices/jandy_device_types.h"
#include "jandy/messages/jandy_message_ids.h"
#include "kernel/data_hub.h"
#include "kernel/hub_events/data_hub_config_event.h"

#include "support/unit_test_mockreplayharness.h"
#include "support/unit_test_protocolmessagebuilder.h"

using namespace AqualinkAutomate;
using namespace AqualinkAutomate::Devices;

//=============================================================================
// Jandy ChemLink device tests.
//
// The panel asks for the readings (command 0x02), and the ChemLink replies to the panel (address
// 0x00). The frames are those that the panel emulator and the ChemLink emulator (Rev T.0.1)
// exchanged. The emulator showed ORP 780 and pH 7.4 for READINGS.
//=============================================================================

namespace
{
	using Frame = std::vector<uint8_t>;

	constexpr uint8_t CHEMLINK_ID{ 0x80 };
	constexpr uint8_t OTHER_CHEMLINK_ID{ 0x81 };

	const Frame REQUEST{ 0x10, 0x02, CHEMLINK_ID, 0x02, 0x94, 0x10, 0x03 };
	const Frame READINGS{ 0x10, 0x02, 0x00, 0x21, 0x02, 0x4e, 0x00, 0x4a, 0x00, 0x00, 0xcd, 0x10, 0x03 };

	const Frame ORP_REQUEST = Test::MessageBuilder::CreateValidChecksummedMessage(CHEMLINK_ID, 0x20, {});
	const Frame ORP_SETTINGS = Test::MessageBuilder::CreateValidChecksummedMessage(0x00, 0x22, { 0x20, 0x02, 0x07, 0x2d, 0x4b, 0x50, 0x3c, 0x00, 0x01, 0x0c, 0x16 });
	const Frame PH_REQUEST = Test::MessageBuilder::CreateValidChecksummedMessage(CHEMLINK_ID, 0x01, {});
	const Frame PH_SETTINGS = Test::MessageBuilder::CreateValidChecksummedMessage(0x00, 0x22, { 0x01, 0x02, 0x07, 0x2d, 0x46, 0x50, 0x3c, 0x00, 0x09, 0x1d, 0x03, 0x0f, 0x00 });

	// Lets a test expire the watchdog. Now() returns the epoch, and PollAll() reads the real clock,
	// so after RearmAtEpoch() the deadline is always in the past.
	struct TestChemlinkDevice : public ChemlinkDevice
	{
		using ChemlinkDevice::ChemlinkDevice;
		std::chrono::steady_clock::time_point Now() const override { return std::chrono::steady_clock::time_point{}; }
		void RearmAtEpoch() { Kick(); }
	};

	struct ChemlinkFixture
	{
		Test::MockReplayHarness harness;
		TestChemlinkDevice device{ std::make_shared<JandyDeviceType>(JandyDeviceId(CHEMLINK_ID)), harness.HubLocatorRef() };
	};
}

BOOST_FIXTURE_TEST_SUITE(ChemlinkDevice_TestSuite, ChemlinkFixture)

BOOST_AUTO_TEST_CASE(Reply_GivesOrpAndPh)
{
	harness.Replay({ REQUEST, READINGS });

	BOOST_TEST(harness.StatisticsHub()->MessageErrors.ChecksumFailures == 0u);
	BOOST_TEST(harness.StatisticsHub()->MessageErrors.DeserializationFailures == 0u);

	BOOST_CHECK(device.ORPMillivolts() == static_cast<uint16_t>(780));
	BOOST_REQUIRE(device.pH().has_value());
	BOOST_CHECK_CLOSE(device.pH().value(), 7.4F, 0.01F);
	BOOST_CHECK_EQUAL(device.DescribeReadings()["orp_mv"].get<int>(), 780);

	BOOST_CHECK(harness.DataHub()->ORP() == 780.0);
	BOOST_CHECK_CLOSE(harness.DataHub()->pH()(), 7.4F, 0.01F);
}

BOOST_AUTO_TEST_CASE(ReplyWithoutOurRequest_IsIgnored)
{
	harness.Replay({ READINGS });
	harness.Replay({ REQUEST, Test::MessageBuilder::CreateValidChecksummedMessage(OTHER_CHEMLINK_ID, 0x02, {}), READINGS });

	BOOST_CHECK(!device.ORPMillivolts().has_value());
	BOOST_CHECK(harness.DataHub()->ORP() == 0.0);
}

BOOST_AUTO_TEST_CASE(NoReplies_ClearTheReadings)
{
	harness.Replay({ REQUEST, READINGS });

	device.RearmAtEpoch();
	Capabilities::Restartable::PollAll();

	BOOST_CHECK(Capabilities::CommsState::Lost == device.Comms());
	BOOST_CHECK(!device.pH().has_value());
	BOOST_CHECK(harness.DataHub()->ORP() == 0.0);
	BOOST_CHECK_EQUAL(harness.DataHub()->pH()(), 0.0F);
}

BOOST_AUTO_TEST_CASE(Settings_ComeInTwoReplies)
{
	std::vector<nlohmann::json> updates;
	harness.DataHub()->ConfigUpdateSignal.connect([&updates](const std::shared_ptr<Kernel::DataHub_ConfigEvent>& event)
	{
		if (const auto json = event->ToJSON(); json.contains("controller"))
		{
			updates.push_back(json.at("controller"));
		}
	});

	harness.Replay({ ORP_REQUEST, ORP_SETTINGS });
	BOOST_REQUIRE(harness.DataHub()->ChemistryController().has_value());
	BOOST_CHECK(!harness.DataHub()->ChemistryController()->Ph.has_value());

	harness.Replay({ PH_REQUEST, PH_SETTINGS });
	harness.Replay({ ORP_REQUEST, ORP_SETTINGS });    // no change

	BOOST_REQUIRE_EQUAL(updates.size(), 2u);
	BOOST_CHECK_EQUAL(updates[1].at("orp").at("setpoint_mv").get<int>(), 750);
	BOOST_CHECK_EQUAL(updates[1].at("ph").at("setpoint").get<double>(), 7.0);

	device.RearmAtEpoch();
	Capabilities::Restartable::PollAll();

	BOOST_CHECK(!harness.DataHub()->ChemistryController().has_value());
	BOOST_REQUIRE_EQUAL(updates.size(), 3u);
	BOOST_CHECK(updates[2].is_null());
}

// The panel does not read the settings again after a person changes one. It sends all of them.
BOOST_AUTO_TEST_CASE(ChangeAtThePanel_IsRead)
{
	harness.Replay({
		Test::MessageBuilder::CreateValidChecksummedMessage(CHEMLINK_ID, 0x03, { 0x01, 0x07, 0x1d, 0x4a, 0x50, 0x3c, 0x00, 0x01, 0x0c, 0x16 }),
		Test::MessageBuilder::CreateValidChecksummedMessage(CHEMLINK_ID, 0x04, { 0x02, 0x07, 0x2d, 0x48, 0x50, 0x3c, 0x01, 0x09, 0x1d, 0x03, 0x0f, 0x00 }) });

	const auto& settings = harness.DataHub()->ChemistryController();
	BOOST_REQUIRE(settings.has_value());
	BOOST_REQUIRE(settings->Orp.has_value() && settings->Ph.has_value());
	BOOST_CHECK_EQUAL(settings->Orp->SetpointMillivolts, 740);
	BOOST_CHECK(Kernel::ChemicalFeeders::Granular == settings->Orp->Feeder);
	BOOST_CHECK_EQUAL(static_cast<int>(settings->Ph->SetpointTenths), 72);
	BOOST_CHECK(Kernel::PhChemicals::Base == settings->Ph->Chemical);

	harness.Replay({ Test::MessageBuilder::CreateValidChecksummedMessage(OTHER_CHEMLINK_ID, 0x03, { 0x01, 0x07, 0x1d, 0x32, 0x50, 0x3c, 0x00, 0x01, 0x0c, 0x16 }) });
	BOOST_CHECK_EQUAL(harness.DataHub()->ChemistryController()->Orp->SetpointMillivolts, 740);
}

// The panel reads the settings only when the ChemLink connects, so the app cannot see them if it
// starts later.
BOOST_AUTO_TEST_CASE(SettingsFromBeforeARestart_AreShownWhenTheChemlinkReplies)
{
	harness.DataHub()->RestoreChemistryController({ .Orp = Kernel::OrpControlSettings{ .SetpointMillivolts = 650 }, .Ph = Kernel::PhControlSettings{ .SetpointTenths = 74 } });
	BOOST_CHECK(!harness.DataHub()->ChemistryController().has_value());

	harness.Replay({ REQUEST, READINGS });

	const auto& settings = harness.DataHub()->ChemistryController();
	BOOST_REQUIRE(settings.has_value() && settings->Orp.has_value() && settings->Ph.has_value());
	BOOST_CHECK_EQUAL(settings->Orp->SetpointMillivolts, 650);
	BOOST_CHECK(settings->Orp->IsCached);
	BOOST_CHECK(settings->Ph->IsCached);

	// Live settings replace their part only.
	harness.Replay({ ORP_REQUEST, ORP_SETTINGS });
	BOOST_CHECK_EQUAL(settings->Orp->SetpointMillivolts, 750);
	BOOST_CHECK(!settings->Orp->IsCached);
	BOOST_CHECK(settings->Ph->IsCached);
}

// The replies can also stop because the serial link stops. Then the ChemLink does not connect again,
// and the panel does not read the settings.
BOOST_AUTO_TEST_CASE(RepliesAfterAPause_ShowTheLastSettings)
{
	harness.Replay({ ORP_REQUEST, ORP_SETTINGS });
	device.RearmAtEpoch();
	Capabilities::Restartable::PollAll();
	BOOST_REQUIRE(!harness.DataHub()->ChemistryController().has_value());

	harness.Replay({ REQUEST, READINGS });

	const auto& settings = harness.DataHub()->ChemistryController();
	BOOST_REQUIRE(settings.has_value() && settings->Orp.has_value());
	BOOST_CHECK_EQUAL(settings->Orp->SetpointMillivolts, 750);
	BOOST_CHECK(settings->Orp->IsCached);
}

BOOST_AUTO_TEST_CASE(SettingsOfAnotherChemlink_AreIgnored)
{
	harness.Replay({ ORP_REQUEST, Test::MessageBuilder::CreateValidChecksummedMessage(OTHER_CHEMLINK_ID, 0x20, {}), ORP_SETTINGS });
	harness.Replay({ PH_REQUEST, Test::MessageBuilder::CreateValidChecksummedMessage(OTHER_CHEMLINK_ID, 0x01, {}), PH_SETTINGS });

	BOOST_CHECK(!device.Settings().has_value());
	BOOST_CHECK(!harness.DataHub()->ChemistryController().has_value());
}

BOOST_AUTO_TEST_SUITE_END()
