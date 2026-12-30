#pragma once

#include <cstdint>
#include <memory>

#include "devices/capabilities/actuation_types.h"
#include "kernel/auxillary_devices/auxillary_device.h"

namespace AqualinkAutomate::Devices::Capabilities
{

	// Mixin for a controller that can set the level of a dimmer or the colour of a colour light. The
	// value is absolute, so a repeated command does no harm.
	class LightController
	{
	public:
		virtual ~LightController() = default;

		// Is this on, and does the panel do such commands?
		virtual bool CanSetLights() const = 0;

		// `percent`: 0 (off) to 100.
		virtual ActuationResult SetLightLevel(const std::shared_ptr<Kernel::AuxillaryDevice>& light, uint8_t percent) = 0;

		// `position`: the place of the colour in the panel's list for this model, from 1. 0 is off.
		// The panel switches the light off and on until it has the colour.
		virtual ActuationResult SetLightColour(const std::shared_ptr<Kernel::AuxillaryDevice>& light, uint8_t position) = 0;

		virtual ActuationPriority ControllerPriority() const = 0;
	};

}
// namespace AqualinkAutomate::Devices::Capabilities
