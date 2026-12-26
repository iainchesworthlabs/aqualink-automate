#pragma once

#include <cstdint>
#include <map>
#include <string>

#include "devices/capabilities/actuation_types.h"

namespace AqualinkAutomate::Devices::Capabilities
{

	// A controller that can read and change the functions of the Spa Link buttons in the menus of the
	// panel. The progress and the result are in DataHub::SpaLink.
	class SpaLinkConfigurator
	{
	public:
		virtual ~SpaLinkConfigurator() = default;

		// False if the controller cannot send keys now, for example because it only listens.
		virtual bool CanEditSpaLink() const = 0;

		virtual ActuationResult ReadSpaLink() = 0;

		// Button number (from 1) to function. The function is a name from the list of the panel, with
		// its number if the panel has the name more than one time: "Swim Jet (2)".
		virtual ActuationResult SetSpaLinkButtons(const std::map<uint8_t, std::string>& buttons) = 0;
	};

}
// namespace AqualinkAutomate::Devices::Capabilities
