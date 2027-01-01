#pragma once

#include <cstdint>
#include <string>
#include <string_view>

#include <boost/uuid/uuid.hpp>

#include "kernel/auxillary_devices/light_description.h"
#include "kernel/body_of_water_ids.h"
#include "kernel/chemistry_controller_change.h"
#include "kernel/circulation.h"
#include "kernel/panel_set_point.h"

namespace AqualinkAutomate::Scheduling { struct ControllerSchedule; }

namespace AqualinkAutomate::Interfaces
{

	class ICommandDispatcher
	{
	public:
		// Busy: at least one capable controller could perform this action but is currently
		// mid-way through an earlier goal on the same shared command channel. Distinct from
		// DeviceNotFound/NoSerialAdapter (nothing could EVER serve this) -- a caller should
		// retry shortly rather than treat it as a hard failure.
		// AmbiguousName: two or more auxiliaries have the given name, and nothing says which one.
		enum class CommandResult
		{
			Success,
			DeviceNotFound,
			NoSerialAdapter,
			UnknownEquipmentType,
			InvalidValue,
			Busy,
			AmbiguousName
		};

		enum class DeviceAction
		{
			On,
			Off,
			Toggle
		};

		virtual ~ICommandDispatcher() = default;

		virtual CommandResult ToggleByUuid(const boost::uuids::uuid& uuid) = 0;
		virtual CommandResult ToggleByLabel(const std::string& label) = 0;
		virtual CommandResult CommandByUuid(const boost::uuids::uuid& uuid, DeviceAction action) = 0;
		virtual CommandResult CommandByLabel(const std::string& label, DeviceAction action) = 0;
		virtual CommandResult SetPoolSetpoint(uint8_t temperature) = 0;
		virtual CommandResult SetSpaSetpoint(uint8_t temperature) = 0;
		// Set the chlorinator output for ONE body. Pool and spa carry INDEPENDENT setpoints on
		// the panel (you can run the spa at 70% and the pool at 40%), so callers must say which
		// they mean rather than the app guessing from whichever body is circulating.
		virtual CommandResult SetChlorinatorPercentage(uint8_t percentage, Kernel::BodyOfWaterIds body) = 0;
		virtual CommandResult SetChlorinatorBoost(bool enable) = 0;
		virtual CommandResult SetCirculationMode(Kernel::CirculationModes mode) = 0;
		// Enable/disable a heater identified by its body of water (Pool/Spa heater, or Shared for
		// the solar heater).
		virtual CommandResult SetHeaterMode(Kernel::BodyOfWaterIds heater_body, bool enable) = 0;

		// Set the level of a dimmer (0 to 100 percent), or select a colour or pattern by the
		// name in its list (see Kernel::ColoursOf). A dispatcher without these has no such lights.
		virtual CommandResult SetLightLevel(const boost::uuids::uuid&, uint8_t) { return CommandResult::UnknownEquipmentType; }
		virtual CommandResult SetLightPattern(const boost::uuids::uuid&, std::string_view) { return CommandResult::UnknownEquipmentType; }
		// Is there a controller that can do this now?
		virtual bool CanSetLight(const Kernel::LightDescription&) const { return false; }

		// Change some settings of the chemistry controller (a ChemLink). InvalidValue if the panel does
		// not accept a value.
		virtual CommandResult ChangeChemistryController(const Kernel::ChemistryControllerChange&) { return CommandResult::DeviceNotFound; }
		virtual bool CanChangeChemistryController() const { return false; }

		// Change a temperature in the settings of the panel, in the unit of the panel. InvalidValue if the
		// panel does not accept the value.
		virtual CommandResult ChangePanelSetPoint(Kernel::PanelSetPoint, uint8_t) { return CommandResult::DeviceNotFound; }
		virtual bool CanChangePanelSetPoint(Kernel::PanelSetPoint) const { return false; }

		virtual CommandResult SelectIAQPageButton(uint8_t button_index) = 0;

		// Create / delete one of the CONTROLLER's own internal programs (its built-in timers) by
		// driving a capable panel's Program menu. Unlike the point actions above these are SPANS and
		// run asynchronously over the bus, so Success means "accepted / queued" -- the caller polls
		// /api/controller/schedules to observe the result. Routed to a ControllerScheduleWriter.
		virtual CommandResult CreateControllerProgram(const Scheduling::ControllerSchedule& program) = 0;
		virtual CommandResult DeleteControllerProgram(const Scheduling::ControllerSchedule& program) = 0;
		// Edit an existing controller program in place: `existing` locates the current row, `desired`
		// carries the new field values it is changed to. Async like the create/delete above.
		virtual CommandResult EditControllerProgram(const Scheduling::ControllerSchedule& existing, const Scheduling::ControllerSchedule& desired) = 0;
		// Re-read the controller's programs into the ControllerScheduleStore. Success == queued.
		virtual CommandResult ReadControllerPrograms() = 0;
		// Is a panel reading the programs now (at start-up or on request)?
		virtual bool IsReadingControllerPrograms() const { return false; }
		// Is any panel present whose Program pages the app can decode (whether or not it may drive them)?
		virtual bool HasControllerProgramSource() const = 0;
	};

}
// namespace AqualinkAutomate::Interfaces
