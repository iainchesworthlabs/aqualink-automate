#pragma once

#include <cstdint>

#include "devices/capabilities/actuation_types.h"
#include "kernel/panel_set_point.h"

namespace AqualinkAutomate::Devices::Capabilities
{

	// Mixin for a controller that can change a temperature in the settings of the panel.
	class PanelSetPointEditor
	{
	public:
		virtual ~PanelSetPointEditor() = default;

		// Is this on, and can the controller send commands now?
		virtual bool CanChangePanelSetPoint(Kernel::PanelSetPoint set_point) const = 0;

		// `degrees` is in the unit of the panel, and in the range that the panel accepts.
		virtual ActuationResult ChangePanelSetPoint(Kernel::PanelSetPoint set_point, uint8_t degrees) = 0;

		virtual ActuationPriority ControllerPriority() const = 0;
	};

}
// namespace AqualinkAutomate::Devices::Capabilities
