#pragma once

#include <cstdint>
#include <expected>
#include <string>
#include <vector>

#include <boost/program_options/options_description.hpp>
#include <boost/program_options/value_semantic.hpp>
#include <boost/program_options/variables_map.hpp>

#include "devices/jandy_device_id.h"
#include "devices/jandy_device_types.h"
#include "devices/jandy_emulated_device_types.h"
#include "errors/options_errors.h"
#include "options/options_option_type.h"
#include "options/validators/feature_switch_validator.h"
#include "options/validators/jandy_device_id_validator.h"
#include "options/validators/jandy_emulated_device_type_validator.h"
#include "options/validators/jandy_light_relay_validator.h"

using namespace AqualinkAutomate::Options;

namespace AqualinkAutomate::Jandy::Options
{

	using JandyEmulatedDevice = std::pair<Devices::JandyEmulatedDeviceTypes, Devices::JandyDeviceType>;
	using JandyEmulatedDeviceCollection = std::vector<JandyEmulatedDevice>;

	struct JandySettings
	{
		static const std::string& AreaName()
		{
			static const std::string AREA_NAME{ "Jandy" };
			return AREA_NAME;
		}

		bool disable_emulation{ false };
		bool disable_presence_gating{ false };     // disable presence-gating (auto-suppress emulation on a detected real Serial Adapter or iAqualink)
		bool allow_network_queries{ false };       // on a network serial link, send the routine Serial Adapter queries also when an iAqualink reports the values
		Kernel::PanelFeatureSwitches panel_features{   // features that depend on the revision of the panel
			.fast_touch_panel = Kernel::FeatureSwitch::Auto,
			.direct_setpoints = Kernel::FeatureSwitch::Auto,
			.direct_switching = Kernel::FeatureSwitch::Auto,
			.change_notices = Kernel::FeatureSwitch::Auto,
			.direct_lights = Kernel::FeatureSwitch::Off,   // not tested on a real panel
			.clock_correction = Kernel::FeatureSwitch::Auto,
			.spa_link_editing = Kernel::FeatureSwitch::Auto,
			.laminar_pattern = Kernel::FeatureSwitch::Off,  // not tested on a real panel
			.chemlink_editing = Kernel::FeatureSwitch::Off,  // not tested on a real panel
			.set_point_editing = Kernel::FeatureSwitch::Off  // not tested on a real panel
		};
		bool devices_selected{ false };            // the person selected the devices to emulate
		bool auto_startup{ false };                // detect the controller from the bus and choose what to emulate
		JandyEmulatedDeviceCollection emulated_devices{};
		std::string navigation_password{};  // 4-digit password for menu navigation
		std::uint32_t chlorinator_setpoint_refresh_interval{ 300 };  // seconds between Set-AquaPure menu re-scrapes of the configured chlorinator % (0 = disabled)
		std::vector<Devices::JandyLightRelay> light_relays{};  // which aux relay switches each colour-light controller

		// The panel features that agree with the other settings.
		Kernel::PanelFeatureSwitches EffectivePanelFeatures() const;
	};

	class OptionsProcessor
	{
	private:
		// Without a value, the option turns the feature on. These options were flags before.
		static boost::program_options::typed_value<Kernel::FeatureSwitch>* FeatureSwitchValue(Kernel::FeatureSwitch default_value = Kernel::FeatureSwitch::Auto)
		{
			return boost::program_options::value<Kernel::FeatureSwitch>()->default_value(default_value, (Kernel::FeatureSwitch::Off == default_value) ? "off" : "auto")->implicit_value(Kernel::FeatureSwitch::On, "on");
		}

		AppOptionPtr OPTION_DISABLEEMULATION{ make_appoption("jandy-disable-emulation", "Disable Jandy controller emulation", boost::program_options::bool_switch()->default_value(false)) };
		AppOptionPtr OPTION_DISABLEPRESENCEGATING{ make_appoption("jandy-disable-presence-gating", "Disable presence-gating. The app then does not stop its emulated Serial Adapter or iAqualink when there can be a real one on the bus", boost::program_options::bool_switch()->default_value(false)) };
		AppOptionPtr OPTION_ALLOWNETWORKQUERIES{ make_appoption("jandy-allow-network-queries", "On a network serial link, send the routine Serial Adapter queries also when an iAqualink reports the same values. If one is late, it can operate the wrong equipment", boost::program_options::bool_switch()->default_value(false)) };
		AppOptionPtr OPTION_FASTTOUCHPANEL{ make_appoption("jandy-fast-touch-panel", "Emulate one more AqualinkTouch at a free address, so that commands are faster: auto, on or off. With auto, it stays off beside a real iAqualink if the panel is older than REV T. With on, a real iAqualink can go offline on such a panel. Each more address is one more place for a late reply", FeatureSwitchValue()) };
		AppOptionPtr OPTION_ONEMESSAGESETPOINTS{ make_appoption("jandy-one-message-setpoints", "Send pool and spa temperature set points in one message: auto, on or off. It needs --jandy-fast-touch-panel", FeatureSwitchValue()) };
		AppOptionPtr OPTION_ONEMESSAGESWITCHING{ make_appoption("jandy-one-message-switching", "Send on/off commands in one message when no Serial Adapter can: auto, on or off. It needs --jandy-fast-touch-panel", FeatureSwitchValue()) };
		AppOptionPtr OPTION_CHANGENOTICES{ make_appoption("jandy-change-notices", "Ask the panel to report each change of the equipment: auto, on or off. It needs --jandy-fast-touch-panel", FeatureSwitchValue()) };
		AppOptionPtr OPTION_ONEMESSAGELIGHTS{ make_appoption("jandy-one-message-lights", "Set the level of a dimmer or the colour of a colour light: auto, on or off. Not tested on a real panel. It needs --jandy-fast-touch-panel", FeatureSwitchValue(Kernel::FeatureSwitch::Off)) };
		AppOptionPtr OPTION_CORRECTPANELCLOCK{ make_appoption("jandy-correct-panel-clock", "Set the clock of the panel to the local time of this computer when it is wrong: auto, on or off. OneTouch emulation must be active, and a time service must keep the clock of this computer correct (Linux only)", FeatureSwitchValue()) };
		AppOptionPtr OPTION_SPALINKEDITING{ make_appoption("jandy-spa-link-editing", "Let a person change what the buttons of a Spa Link do, on the Settings page: auto, on or off. OneTouch emulation must be active", FeatureSwitchValue()) };
		AppOptionPtr OPTION_LAMINARPATTERN{ make_appoption("jandy-laminar-pattern", "Select the pattern of the laminar jets in the menus of the panel: auto, on or off. Not tested on a real panel. OneTouch emulation must be active", FeatureSwitchValue(Kernel::FeatureSwitch::Off)) };
		AppOptionPtr OPTION_CHEMLINKEDITING{ make_appoption("jandy-chemlink-editing", "Let a person change the settings of a ChemLink, such as the pH and ORP set points: auto, on or off. The settings control the chemical feeders. Not tested on a real panel. OneTouch emulation must be active", FeatureSwitchValue(Kernel::FeatureSwitch::Off)) };
		AppOptionPtr OPTION_SETPOINTEDITING{ make_appoption("jandy-set-point-editing", "Let a person change the freeze protection set point and, on a panel with one body of water, the second pool set point: auto, on or off. Not tested on a real panel", FeatureSwitchValue(Kernel::FeatureSwitch::Off)) };
		AppOptionPtr OPTION_AUTOSTARTUP{ make_appoption("jandy-auto-startup", "Detect the controller type and revision from the bus, then select what to emulate and where to get data (overrides --jandy-device-type)", boost::program_options::bool_switch()->default_value(false)) };
		AppOptionPtr OPTION_EMULATEDDEVICETYPE{ make_appoption("jandy-device-type", "Jandy emulation types, with a space between them (example: iaq onetouch)", boost::program_options::value<std::vector<Devices::JandyEmulatedDeviceTypes>>()->multitoken()) };
		AppOptionPtr OPTION_EMULATEDDEVICEID{ make_appoption("jandy-device-id", "Hex device IDs, with a space between them (example: 0xa1 0x41)", boost::program_options::value<std::vector<Devices::JandyDeviceId>>()->multitoken()) };
		AppOptionPtr OPTION_NAVPASSWORD{ make_appoption("jandy-nav-password", "4-digit password for the Jandy menus that have password protection", boost::program_options::value<std::string>()->default_value("")) };
		AppOptionPtr OPTION_CHLORINATORSETPOINTREFRESH{ make_appoption("chlorinator-setpoint-refresh-interval", "Seconds between the times when the app reads the chlorinator Pool/Spa % again from the Set AquaPure menu (0 disables). OneTouch or iAQ emulation must be active", boost::program_options::value<std::uint32_t>()->default_value(300)) };
		AppOptionPtr OPTION_LIGHTRELAYS{ make_appoption("jandy-light-aux-map", "Pairs of a colour-light controller and its aux relay, with a space between them (example: 0xf0=Aux3 0xf1=AuxB1). The app can then switch the lights", boost::program_options::value<std::vector<Devices::JandyLightRelay>>()->multitoken()) };

		const std::vector<AppOptionPtr> JandyOptionsCollection
		{
			OPTION_DISABLEEMULATION,
			OPTION_DISABLEPRESENCEGATING,
			OPTION_ALLOWNETWORKQUERIES,
			OPTION_FASTTOUCHPANEL,
			OPTION_ONEMESSAGESETPOINTS,
			OPTION_ONEMESSAGESWITCHING,
			OPTION_CHANGENOTICES,
			OPTION_ONEMESSAGELIGHTS,
			OPTION_CORRECTPANELCLOCK,
			OPTION_SPALINKEDITING,
			OPTION_LAMINARPATTERN,
			OPTION_CHEMLINKEDITING,
			OPTION_SETPOINTEDITING,
			OPTION_AUTOSTARTUP,
			OPTION_EMULATEDDEVICETYPE,
			OPTION_EMULATEDDEVICEID,
			OPTION_NAVPASSWORD,
			OPTION_CHLORINATORSETPOINTREFRESH,
			OPTION_LIGHTRELAYS
		};

	public:
		using SettingsType = JandySettings;

	public:
		std::string Name() const { return SettingsType::AreaName(); }
		boost::program_options::options_description Options() const;

		void Validate(const boost::program_options::variables_map& vm) const;
		std::expected<SettingsType, ErrorCodes::Options_ErrorCodes> Process(boost::program_options::variables_map& vm) const;
	};

}
// namespace AqualinkAutomate::Jandy::Options
