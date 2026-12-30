#pragma once

#include "devices/capabilities/actuation_types.h"
#include "kernel/chemistry_controller_change.h"

namespace AqualinkAutomate::Devices::Capabilities
{

	// Mixin for a controller that can change the settings of a ChemLink in the menus of the panel.
	class ChemistryControllerEditor
	{
	public:
		virtual ~ChemistryControllerEditor() = default;

		// Is this on, is there a ChemLink, and can the controller send commands?
		virtual bool CanChangeChemistryController() const = 0;

		virtual ActuationResult ChangeChemistryController(const Kernel::ChemistryControllerChange& change) = 0;

		virtual ActuationPriority ControllerPriority() const = 0;
	};

}
// namespace AqualinkAutomate::Devices::Capabilities
