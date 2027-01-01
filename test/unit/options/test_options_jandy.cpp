#include <boost/test/unit_test.hpp>

#include <boost/program_options.hpp>

#include "options/options.h"
#include "jandy/options/options_jandy.h"
#include "pentair/options/options_pentair.h"

using namespace AqualinkAutomate;
namespace po = boost::program_options;

namespace
{
	auto RunFullPipeline(const std::vector<const char*>& args)
		-> std::expected<Options::Settings, AqualinkAutomate::ErrorCodes::Options_ErrorCodes>
	{
		return Options::Initialise()
			| Options::Add(Options::App::OptionsProcessor{})
			| Options::Add(Options::Developer::OptionsProcessor{})
			| Options::Add(Options::Equipment::OptionsProcessor{})
			| Options::Add(Options::Mqtt::OptionsProcessor{})
			| Options::Add(Options::Serial::OptionsProcessor{})
			| Options::Add(Options::Web::OptionsProcessor{})
			| Options::Add(Jandy::Options::OptionsProcessor{})
			| Options::Add(Pentair::Options::OptionsProcessor{})
			| Options::Parse(static_cast<int>(args.size()), const_cast<char**>(args.data()))
			| Options::Notify()
			| Options::Validate()
			| Options::Process(
				Options::App::OptionsProcessor{},
				Options::Developer::OptionsProcessor{},
				Options::Equipment::OptionsProcessor{},
				Options::Mqtt::OptionsProcessor{},
				Options::Serial::OptionsProcessor{},
				Options::Web::OptionsProcessor{},
				Jandy::Options::OptionsProcessor{},
				Pentair::Options::OptionsProcessor{})
			| Options::Finalise();
	}
}

BOOST_AUTO_TEST_SUITE(TestSuite_OptionsJandy)

//=============================================================================
// DEVICE TYPES: space-separated (multitoken) parsing via the boost::po validator
//=============================================================================

BOOST_AUTO_TEST_CASE(Test_Jandy_SingleDeviceType)
{
	auto result = RunFullPipeline({ "program", "--jandy-device-type", "IAQ" });
	BOOST_REQUIRE(result.has_value());

	auto jandy = result.value().Get<Jandy::Options::JandySettings>();
	BOOST_REQUIRE(jandy.has_value());

	const auto& devices = jandy.value().get().emulated_devices;
	BOOST_REQUIRE_EQUAL(devices.size(), 1);
	BOOST_CHECK(devices[0].first == Devices::JandyEmulatedDeviceTypes::IAQ);
}

BOOST_AUTO_TEST_CASE(Test_Jandy_TwoDeviceTypes)
{
	auto result = RunFullPipeline({ "program", "--jandy-device-type", "iaq", "onetouch" });
	BOOST_REQUIRE(result.has_value());

	auto jandy = result.value().Get<Jandy::Options::JandySettings>();
	BOOST_REQUIRE(jandy.has_value());

	const auto& devices = jandy.value().get().emulated_devices;
	BOOST_REQUIRE_EQUAL(devices.size(), 2);
	BOOST_CHECK(devices[0].first == Devices::JandyEmulatedDeviceTypes::IAQ);
	BOOST_CHECK(devices[1].first == Devices::JandyEmulatedDeviceTypes::OneTouch);
}

BOOST_AUTO_TEST_CASE(Test_Jandy_DeviceTypes_CaseInsensitive)
{
	auto result = RunFullPipeline({ "program", "--jandy-device-type", "iaq" });
	BOOST_REQUIRE(result.has_value());

	auto jandy = result.value().Get<Jandy::Options::JandySettings>();
	BOOST_REQUIRE(jandy.has_value());

	const auto& devices = jandy.value().get().emulated_devices;
	BOOST_REQUIRE_EQUAL(devices.size(), 1);
	BOOST_CHECK(devices[0].first == Devices::JandyEmulatedDeviceTypes::IAQ);
}

BOOST_AUTO_TEST_CASE(Test_Jandy_ThreeDeviceTypes)
{
	auto result = RunFullPipeline({ "program", "--jandy-device-type", "iaq", "onetouch", "serialadapter" });
	BOOST_REQUIRE(result.has_value());

	auto jandy = result.value().Get<Jandy::Options::JandySettings>();
	BOOST_REQUIRE(jandy.has_value());

	const auto& devices = jandy.value().get().emulated_devices;
	BOOST_REQUIRE_EQUAL(devices.size(), 3);
	BOOST_CHECK(devices[0].first == Devices::JandyEmulatedDeviceTypes::IAQ);
	BOOST_CHECK(devices[1].first == Devices::JandyEmulatedDeviceTypes::OneTouch);
	BOOST_CHECK(devices[2].first == Devices::JandyEmulatedDeviceTypes::SerialAdapter);
}

BOOST_AUTO_TEST_CASE(Test_Jandy_DeviceTypes_InvalidType_ReturnsError)
{
	// The validator throws validation_error during parsing; the pipeline converts
	// that into a clean OptionsParsingFailed result (rather than an uncaught throw).
	auto result = RunFullPipeline({ "program", "--jandy-device-type", "bogus" });
	BOOST_CHECK(!result.has_value());
}

BOOST_AUTO_TEST_CASE(Test_Jandy_AllowNetworkQueries)
{
	auto without = RunFullPipeline({ "program" });
	BOOST_REQUIRE(without.has_value());
	BOOST_CHECK(!without.value().Get<Jandy::Options::JandySettings>().value().get().allow_network_queries);

	auto with = RunFullPipeline({ "program", "--jandy-allow-network-queries" });
	BOOST_REQUIRE(with.has_value());
	BOOST_CHECK(with.value().Get<Jandy::Options::JandySettings>().value().get().allow_network_queries);
}

// The revision of the panel selects these features, unless the person does.
BOOST_AUTO_TEST_CASE(Test_Jandy_PanelFeatures)
{
	using enum Kernel::FeatureSwitch;
	const auto features = [](const std::vector<const char*>& args)
	{
		const auto result = RunFullPipeline(args);
		BOOST_REQUIRE(result.has_value());
		return result.value().Get<Jandy::Options::JandySettings>().value().get().EffectivePanelFeatures();
	};

	const auto defaults = features({ "program" });
	for (const auto value : { defaults.fast_touch_panel, defaults.direct_setpoints, defaults.direct_switching, defaults.change_notices, defaults.clock_correction, defaults.spa_link_editing })
	{
		BOOST_CHECK(Auto == value);
	}

	// Not tested on a real panel yet.
	BOOST_CHECK(Off == defaults.direct_lights);
	BOOST_CHECK(Off == defaults.laminar_pattern);
	BOOST_CHECK(On == features({ "program", "--jandy-laminar-pattern" }).laminar_pattern);
	BOOST_CHECK(Off == defaults.chemlink_editing);
	BOOST_CHECK(On == features({ "program", "--jandy-chemlink-editing" }).chemlink_editing);
	BOOST_CHECK(Off == defaults.set_point_editing);
	BOOST_CHECK(On == features({ "program", "--jandy-set-point-editing" }).set_point_editing);

	// Without a value, as before when these were flags.
	BOOST_CHECK(On == features({ "program", "--jandy-fast-touch-panel" }).fast_touch_panel);
	BOOST_CHECK(On == features({ "program", "--jandy-correct-panel-clock" }).clock_correction);
	BOOST_CHECK(On == features({ "program", "--jandy-spa-link-editing", "true" }).spa_link_editing);
	BOOST_CHECK(Off == features({ "program", "--jandy-spa-link-editing", "off" }).spa_link_editing);
	BOOST_CHECK(Off == features({ "program", "--jandy-correct-panel-clock", "false" }).clock_correction);
	BOOST_CHECK(Auto == features({ "program", "--jandy-change-notices", "auto" }).change_notices);
	BOOST_CHECK(!RunFullPipeline({ "program", "--jandy-change-notices", "sometimes" }).has_value());

	// The direct features need the fast touch panel.
	for (const auto* option : { "--jandy-one-message-setpoints", "--jandy-one-message-switching", "--jandy-change-notices", "--jandy-one-message-lights" })
	{
		BOOST_CHECK(On == features({ "program", option }).fast_touch_panel);
		BOOST_CHECK(!RunFullPipeline({ "program", option, "--jandy-fast-touch-panel", "off" }).has_value());
	}

	// The app adds no address to a list of devices that the person selected.
	BOOST_CHECK(Off == features({ "program", "--jandy-device-type", "onetouch" }).fast_touch_panel);
	BOOST_CHECK(On == features({ "program", "--jandy-device-type", "onetouch", "--jandy-fast-touch-panel", "on" }).fast_touch_panel);

	const auto listening = features({ "program", "--jandy-disable-emulation", "--jandy-fast-touch-panel", "on" });
	BOOST_CHECK(Off == listening.fast_touch_panel);
	BOOST_CHECK(Off == listening.clock_correction);
}

//=============================================================================
// PRESENCE GATING opt-out (--jandy-disable-presence-gating)
//=============================================================================

BOOST_AUTO_TEST_CASE(Test_Jandy_PresenceGating_DefaultsEnabled)
{
	auto result = RunFullPipeline({ "program" });
	BOOST_REQUIRE(result.has_value());

	auto jandy = result.value().Get<Jandy::Options::JandySettings>();
	BOOST_REQUIRE(jandy.has_value());
	BOOST_CHECK(!jandy.value().get().disable_presence_gating);
}

BOOST_AUTO_TEST_CASE(Test_Jandy_PresenceGating_DisableFlag)
{
	auto result = RunFullPipeline({ "program", "--jandy-disable-presence-gating" });
	BOOST_REQUIRE(result.has_value());

	auto jandy = result.value().Get<Jandy::Options::JandySettings>();
	BOOST_REQUIRE(jandy.has_value());
	BOOST_CHECK(jandy.value().get().disable_presence_gating);
}

//=============================================================================
// DEVICE IDS: space-separated (multitoken) parsing via the boost::po validator
//=============================================================================

BOOST_AUTO_TEST_CASE(Test_Jandy_SingleDeviceId)
{
	auto result = RunFullPipeline({ "program", "--jandy-device-type", "IAQ", "--jandy-device-id", "0xA1" });
	BOOST_REQUIRE(result.has_value());

	auto jandy = result.value().Get<Jandy::Options::JandySettings>();
	BOOST_REQUIRE(jandy.has_value());

	const auto& devices = jandy.value().get().emulated_devices;
	BOOST_REQUIRE_EQUAL(devices.size(), 1);
	BOOST_CHECK_EQUAL(devices[0].second.Id()(), 0xA1);
}

BOOST_AUTO_TEST_CASE(Test_Jandy_TwoDeviceIds)
{
	auto result = RunFullPipeline({ "program", "--jandy-device-type", "iaq", "onetouch", "--jandy-device-id", "0xa1", "0x41" });
	BOOST_REQUIRE(result.has_value());

	auto jandy = result.value().Get<Jandy::Options::JandySettings>();
	BOOST_REQUIRE(jandy.has_value());

	const auto& devices = jandy.value().get().emulated_devices;
	BOOST_REQUIRE_EQUAL(devices.size(), 2);
	BOOST_CHECK_EQUAL(devices[0].second.Id()(), 0xA1);
	BOOST_CHECK_EQUAL(devices[1].second.Id()(), 0x41);
}

BOOST_AUTO_TEST_CASE(Test_Jandy_DeviceIds_InvalidHex_ReturnsError)
{
	auto result = RunFullPipeline({ "program", "--jandy-device-type", "IAQ", "--jandy-device-id", "0xZZ" });
	BOOST_CHECK(!result.has_value());
}

BOOST_AUTO_TEST_CASE(Test_Jandy_DeviceIds_MissingPrefix_ReturnsError)
{
	auto result = RunFullPipeline({ "program", "--jandy-device-type", "IAQ", "--jandy-device-id", "A1" });
	BOOST_CHECK(!result.has_value());
}

//=============================================================================
// PLACEMENT VALIDATION: Table 1 addressing rules (id-in-range, unique, per-type count)
//=============================================================================

BOOST_AUTO_TEST_CASE(Test_Jandy_DeviceId_OutOfRangeForType_ReturnsError)
{
	// 0x48 is a Serial Adapter slot; a OneTouch may only occupy 0x40-0x43.
	auto result = RunFullPipeline({ "program", "--jandy-device-type", "onetouch", "--jandy-device-id", "0x48" });
	BOOST_CHECK(!result.has_value());
}

BOOST_AUTO_TEST_CASE(Test_Jandy_DeviceId_InRangeForType_Succeeds)
{
	// 0x42 is a valid OneTouch instance address.
	auto result = RunFullPipeline({ "program", "--jandy-device-type", "onetouch", "--jandy-device-id", "0x42" });
	BOOST_REQUIRE(result.has_value());

	auto jandy = result.value().Get<Jandy::Options::JandySettings>();
	BOOST_REQUIRE(jandy.has_value());
	BOOST_CHECK_EQUAL(jandy.value().get().emulated_devices[0].second.Id()(), 0x42);
}

BOOST_AUTO_TEST_CASE(Test_Jandy_IAQ_AcceptsAqualinkTouchRange)
{
	// The IAQ emulation may stand up either as a legacy iAQ (0xA0-0xA3) or an AqualinkTouch
	// page device (0x30-0x33); 0x33 must be accepted.
	auto result = RunFullPipeline({ "program", "--jandy-device-type", "iaq", "--jandy-device-id", "0x33" });
	BOOST_REQUIRE(result.has_value());

	auto jandy = result.value().Get<Jandy::Options::JandySettings>();
	BOOST_REQUIRE(jandy.has_value());
	BOOST_CHECK_EQUAL(jandy.value().get().emulated_devices[0].second.Id()(), 0x33);
}

BOOST_AUTO_TEST_CASE(Test_Jandy_DuplicateDeviceIds_ReturnsError)
{
	// Two emulated devices cannot share a bus address.
	auto result = RunFullPipeline({ "program", "--jandy-device-type", "onetouch", "onetouch", "--jandy-device-id", "0x41", "0x41" });
	BOOST_CHECK(!result.has_value());
}

BOOST_AUTO_TEST_CASE(Test_Jandy_TooManyOfAType_ReturnsError)
{
	// Only two Serial Adapter instances exist on the bus (0x48, 0x49); a third is rejected.
	auto result = RunFullPipeline({ "program", "--jandy-device-type", "serialadapter", "serialadapter", "serialadapter" });
	BOOST_CHECK(!result.has_value());
}

//=============================================================================
// DEFAULT IDS: types without explicit IDs get defaults
//=============================================================================

BOOST_AUTO_TEST_CASE(Test_Jandy_DefaultIds_Assigned)
{
	auto result = RunFullPipeline({ "program", "--jandy-device-type", "iaq", "onetouch" });
	BOOST_REQUIRE(result.has_value());

	auto jandy = result.value().Get<Jandy::Options::JandySettings>();
	BOOST_REQUIRE(jandy.has_value());

	const auto& devices = jandy.value().get().emulated_devices;
	BOOST_REQUIRE_EQUAL(devices.size(), 2);
	BOOST_CHECK_EQUAL(devices[0].second.Id()(), 0xA1);  // Default IAQ id
	BOOST_CHECK_EQUAL(devices[1].second.Id()(), 0x41);  // Default OneTouch id
}

//=============================================================================
// CHLORINATOR SETPOINT REFRESH INTERVAL (--chlorinator-setpoint-refresh-interval)
//=============================================================================

BOOST_AUTO_TEST_CASE(Test_Jandy_ChlorinatorSetpointRefresh_DefaultsTo300)
{
	auto result = RunFullPipeline({ "program" });
	BOOST_REQUIRE(result.has_value());

	auto jandy = result.value().Get<Jandy::Options::JandySettings>();
	BOOST_REQUIRE(jandy.has_value());
	BOOST_CHECK_EQUAL(jandy.value().get().chlorinator_setpoint_refresh_interval, 300u);
}

BOOST_AUTO_TEST_CASE(Test_Jandy_ChlorinatorSetpointRefresh_ExplicitValue)
{
	auto result = RunFullPipeline({ "program", "--chlorinator-setpoint-refresh-interval", "120" });
	BOOST_REQUIRE(result.has_value());

	auto jandy = result.value().Get<Jandy::Options::JandySettings>();
	BOOST_REQUIRE(jandy.has_value());
	BOOST_CHECK_EQUAL(jandy.value().get().chlorinator_setpoint_refresh_interval, 120u);
}

BOOST_AUTO_TEST_CASE(Test_Jandy_ChlorinatorSetpointRefresh_ZeroDisables)
{
	auto result = RunFullPipeline({ "program", "--chlorinator-setpoint-refresh-interval", "0" });
	BOOST_REQUIRE(result.has_value());

	auto jandy = result.value().Get<Jandy::Options::JandySettings>();
	BOOST_REQUIRE(jandy.has_value());
	BOOST_CHECK_EQUAL(jandy.value().get().chlorinator_setpoint_refresh_interval, 0u);
}

//=============================================================================
// LIGHT RELAYS: --jandy-light-aux-map
//=============================================================================

BOOST_AUTO_TEST_CASE(Test_Jandy_LightAuxMap_ParsesPairs)
{
	auto result = RunFullPipeline({ "program", "--jandy-light-aux-map", "0xf0=Aux3", "0xF1=AuxB1" });
	BOOST_REQUIRE(result.has_value());

	auto jandy = result.value().Get<Jandy::Options::JandySettings>();
	BOOST_REQUIRE(jandy.has_value());

	const auto& relays = jandy.value().get().light_relays;
	BOOST_REQUIRE_EQUAL(relays.size(), 2);
	BOOST_CHECK_EQUAL(relays[0].Light(), 0xF0);
	BOOST_CHECK(relays[0].Relay == Auxillaries::JandyAuxillaryIds::Aux_3);
	BOOST_CHECK_EQUAL(relays[1].Light(), 0xF1);
	BOOST_CHECK(relays[1].Relay == Auxillaries::JandyAuxillaryIds::Aux_B1);
}

BOOST_AUTO_TEST_CASE(Test_Jandy_LightAuxMap_RejectsBadPairs)
{
	BOOST_CHECK(!RunFullPipeline({ "program", "--jandy-light-aux-map", "0xf0" }).has_value());          // no relay
	BOOST_CHECK(!RunFullPipeline({ "program", "--jandy-light-aux-map", "0x41=Aux3" }).has_value());     // not a light id
	BOOST_CHECK(!RunFullPipeline({ "program", "--jandy-light-aux-map", "0xf0=Spa" }).has_value());      // not an aux
	BOOST_CHECK(!RunFullPipeline({ "program", "--jandy-light-aux-map", "0xf0=Aux3", "0xf0=Aux4" }).has_value());   // mapped twice
}

BOOST_AUTO_TEST_SUITE_END()
