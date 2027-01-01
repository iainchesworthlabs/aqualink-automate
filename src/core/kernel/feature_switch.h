#pragma once

#include <cstdint>

namespace AqualinkAutomate::Kernel
{

	// How the person set a feature that not all panels have.
	enum class FeatureSwitch : std::uint8_t
	{
		Auto,   // on if the revision of the panel has it, and no other device on the bus needs it off
		On,     // on in each case
		Off
	};

	// Only a system that controls a real pool turns these on (see jandy.cpp), so the default is off.
	struct PanelFeatureSwitches
	{
		FeatureSwitch fast_touch_panel{ FeatureSwitch::Off };   // one more emulated AqualinkTouch at a free 0x30-0x32 address
		FeatureSwitch direct_setpoints{ FeatureSwitch::Off };   // its 0xA0-0xA2 half, for one-message set points
		FeatureSwitch direct_switching{ FeatureSwitch::Off };   // the same half, for on/off commands
		FeatureSwitch change_notices{ FeatureSwitch::Off };     // the same half, to hear of each change
		FeatureSwitch direct_lights{ FeatureSwitch::Off };      // the same half, for the level or colour of a light
		FeatureSwitch clock_correction{ FeatureSwitch::Off };   // set the clock of the panel when it is wrong
		FeatureSwitch spa_link_editing{ FeatureSwitch::Off };   // change what the buttons of a Spa Link do
		FeatureSwitch laminar_pattern{ FeatureSwitch::Off };    // select the pattern of the laminar jets
		FeatureSwitch chemlink_editing{ FeatureSwitch::Off };   // change the settings of a ChemLink
		FeatureSwitch set_point_editing{ FeatureSwitch::Off };  // change the freeze set point and the second pool set point
	};

}
// namespace AqualinkAutomate::Kernel
