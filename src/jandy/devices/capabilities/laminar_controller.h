#pragma once

#include "devices/capabilities/actuation_types.h"
#include "kernel/auxillary_devices/light_description.h"

namespace AqualinkAutomate::Devices::Capabilities
{

	// Mixin for a controller that can select the pattern of the laminar jets.
	class LaminarController
	{
	public:
		virtual ~LaminarController() = default;

		// Is this on, and can the controller send commands?
		virtual bool CanSetLaminarPattern() const = 0;

		// Switches the lights on also, because the panel has no other way.
		virtual ActuationResult SetLaminarPattern(Kernel::LightPatterns pattern) = 0;

		virtual ActuationPriority ControllerPriority() const = 0;
	};

}
// namespace AqualinkAutomate::Devices::Capabilities
