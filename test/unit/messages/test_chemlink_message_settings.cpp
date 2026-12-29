#include <cstdint>
#include <span>
#include <string>
#include <vector>

#include <boost/test/unit_test.hpp>
#include <nlohmann/json.hpp>

#include "jandy/messages/chemlink/chemlink_message_settings.h"
#include "kernel/chemistry_controller_settings.h"

using namespace AqualinkAutomate;
using namespace AqualinkAutomate::Messages;

// The payloads are those that the ChemLink emulator sent (docs/alwin32/aquatemp-wtrmatic.md).

namespace
{
	bool Decode(ChemlinkMessage_Settings& msg, const std::vector<uint8_t>& payload)
	{
		std::vector<uint8_t> packet{ 0x10, 0x02, 0x00, 0x22 };
		packet.insert(packet.end(), payload.begin(), payload.end());
		packet.insert(packet.end(), { 0x00, 0x10, 0x03 });
		return msg.DeserializeContents(std::span<const uint8_t>(packet));
	}
}

BOOST_AUTO_TEST_SUITE(ChemlinkMessage_Settings_TestSuite)

BOOST_AUTO_TEST_CASE(OrpSettings)
{
	ChemlinkMessage_Settings msg;
	BOOST_REQUIRE(Decode(msg, { 0x20, 0x02, 0x07, 0x2d, 0x4b, 0x50, 0x3c, 0x00, 0x01, 0x0c, 0x16 }));

	const nlohmann::json settings = Kernel::ChemistryControllerSettings{ .Orp = msg.Orp(), .Ph = msg.Ph() };
	BOOST_CHECK_EQUAL(settings.dump(), nlohmann::json::parse(R"({
		"orp": { "setpoint_mv": 750, "high_alert_mv": 800, "low_alert_mv": 600, "feeder": "Liquid", "feed_seconds": 15.0, "feed_continuous": false,
			"delay_minutes": 45, "wait_for_ph": false, "stop_ph": true, "next_cleaning": "12-22", "cached": false },
		"ph": null })").dump());
}

BOOST_AUTO_TEST_CASE(PhSettings)
{
	ChemlinkMessage_Settings msg;
	BOOST_REQUIRE(Decode(msg, { 0x01, 0x05, 0x0f, 0x05, 0x50, 0x4f, 0x4a, 0x01, 0x07, 0x1e, 0x0c, 0x0f, 0xfb }));

	const nlohmann::json settings = Kernel::ChemistryControllerSettings{ .Orp = msg.Orp(), .Ph = msg.Ph() };
	BOOST_CHECK_EQUAL(settings.dump(), nlohmann::json::parse(R"({
		"orp": null,
		"ph": { "setpoint": 8.0, "high_alert": 7.9, "low_alert": 7.4, "feeder": "ErosionLowPressure", "chemical": "Base",
			"feed_seconds": 600.0, "feed_continuous": false, "delay_minutes": 5, "next_cleaning": "07-30", "next_calibration": "12-15", "cached": false } })").dump());
}

BOOST_AUTO_TEST_CASE(UnknownValues_AreNotGuessed)
{
	ChemlinkMessage_Settings msg;
	BOOST_REQUIRE(Decode(msg, { 0x20, 0x09, 0xff, 0x2d, 0x4b, 0x50, 0x3c, 0x00, 0x01, 0x00, 0x00 }));

	BOOST_REQUIRE(msg.Orp().has_value());
	BOOST_CHECK(Kernel::ChemicalFeeders::Unknown == msg.Orp()->Feeder);
	BOOST_CHECK(!msg.Orp()->Feed.has_value());
	BOOST_CHECK(!msg.Orp()->NextCleaning.has_value());

	// A continuous feed has no time.
	BOOST_REQUIRE(Decode(msg, { 0x20, 0x06, 0x11, 0x2d, 0x4b, 0x50, 0x3c, 0x00, 0x01, 0x0c, 0x16 }));
	const nlohmann::json settings = Kernel::ChemistryControllerSettings{ .Orp = msg.Orp() };
	BOOST_CHECK_EQUAL(settings.at("orp").at("feeder").get<std::string>(), "Salt");
	BOOST_CHECK_EQUAL(settings.at("orp").at("feed_continuous").get<bool>(), true);
	BOOST_CHECK(settings.at("orp").at("feed_seconds").is_null());
}

BOOST_AUTO_TEST_CASE(ShortOrOtherReply_HasNoSettings)
{
	ChemlinkMessage_Settings msg;

	// The last byte of the date would be the checksum.
	BOOST_REQUIRE(Decode(msg, { 0x20, 0x02, 0x07, 0x2d, 0x4b, 0x50, 0x3c, 0x00, 0x01, 0x0c }));
	BOOST_CHECK(!msg.Orp().has_value());

	BOOST_REQUIRE(Decode(msg, { 0x05, 0x02, 0x07, 0x2d, 0x4b, 0x50, 0x3c, 0x00, 0x01, 0x0c, 0x16, 0x00 }));
	BOOST_CHECK(!msg.Orp().has_value());
	BOOST_CHECK(!msg.Ph().has_value());
}

BOOST_AUTO_TEST_SUITE_END()
