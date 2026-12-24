#include <format>
#include <memory>
#include <string>
#include <string_view>

#include <magic_enum/magic_enum.hpp>

#include "devices/capabilities/chlorinator_controller.h"
#include "devices/capabilities/circulation_controller.h"
#include "devices/capabilities/controller_schedule_writer.h"
#include "devices/capabilities/device_actuator.h"
#include "devices/capabilities/heater_controller.h"
#include "devices/capabilities/page_navigator.h"
#include "devices/capabilities/setpoint_controller.h"
#include "auxillaries/jandy_auxillary_id.h"
#include "devices/command_dispatcher.h"
#include "kernel/auxillary_traits/auxillary_traits_helpers.h"
#include "logging/logging.h"
#include "scheduling/controller_schedule.h"

using namespace AqualinkAutomate::Logging;

namespace AqualinkAutomate::Devices
{

	namespace
	{
		constexpr Capabilities::ActuationAction ToActuationAction(Interfaces::ICommandDispatcher::DeviceAction action)
		{
			switch (action)
			{
			case Interfaces::ICommandDispatcher::DeviceAction::On:  return Capabilities::ActuationAction::On;
			case Interfaces::ICommandDispatcher::DeviceAction::Off: return Capabilities::ActuationAction::Off;
			default:                                                return Capabilities::ActuationAction::Toggle;
			}
		}

		constexpr std::string_view ActionVerb(Interfaces::ICommandDispatcher::DeviceAction action)
		{
			switch (action)
			{
			case Interfaces::ICommandDispatcher::DeviceAction::On:  return "turn on";
			case Interfaces::ICommandDispatcher::DeviceAction::Off: return "turn off";
			default:                                                return "toggle";
			}
		}

		std::string DeviceLabel(const std::shared_ptr<Kernel::AuxillaryDevice>& device)
		{
			if (device && device->AuxillaryTraits.Has(Kernel::AuxillaryTraitsTypes::LabelTrait{}))
			{
				return *(device->AuxillaryTraits[Kernel::AuxillaryTraitsTypes::LabelTrait{}]);
			}

			return "equipment";
		}

		// The device that acts on a command for `device`: the relay that drives it when it has
		// one (a colour light), else the device itself. Null when that relay is no longer known.
		std::shared_ptr<Kernel::AuxillaryDevice> ActuationTarget(const Kernel::DataHub& data_hub, const std::shared_ptr<Kernel::AuxillaryDevice>& device)
		{
			const auto relay_id = device->AuxillaryTraits.TryGet(Kernel::AuxillaryTraitsTypes::DrivingRelayTrait{});
			return relay_id.has_value() ? data_hub.Devices.FindById(relay_id.value()) : device;
		}
	}
	// unnamed namespace

	CommandDispatcher::CommandDispatcher(std::shared_ptr<Kernel::DataHub> data_hub, std::shared_ptr<Kernel::EquipmentHub> equipment_hub)
		: m_DataHub(std::move(data_hub))
		, m_EquipmentHub(std::move(equipment_hub))
	{
	}

	CommandDispatcher::CommandResult CommandDispatcher::ToggleByUuid(const boost::uuids::uuid& uuid)
	{
		return CommandByUuid(uuid, DeviceAction::Toggle);
	}

	CommandDispatcher::CommandResult CommandDispatcher::ToggleByLabel(const std::string& label)
	{
		return CommandByLabel(label, DeviceAction::Toggle);
	}

	CommandDispatcher::CommandResult CommandDispatcher::CommandByUuid(const boost::uuids::uuid& uuid, DeviceAction action)
	{
		auto device = m_DataHub->Devices.FindById(uuid);
		if (!device)
		{
			LogWarning(Channel::Devices, "CommandDispatcher: Device not found by UUID");
			return CommandResult::DeviceNotFound;
		}

		const auto target = ActuationTarget(*m_DataHub, device);
		if (!target)
		{
			LogWarning(Channel::Devices, std::format("CommandDispatcher: The relay that drives '{}' is not known", DeviceLabel(device)));
			return CommandResult::DeviceNotFound;
		}

		const std::string what{ std::format("{} '{}'", ActionVerb(action), DeviceLabel(device)) };
		return DispatchToCapable<Capabilities::DeviceActuator>(
			what,
			[&target, &action](Capabilities::DeviceActuator& actuator) { return actuator.ActuateDevice(target, ToActuationAction(action)); },
			CommandResult::NoSerialAdapter);
	}

	CommandDispatcher::CommandResult CommandDispatcher::CommandByLabel(const std::string& label, DeviceAction action)
	{
		auto matches = m_DataHub->Devices.FindByLabel(label);
		std::shared_ptr<Kernel::AuxillaryDevice> device;
		if (!matches.empty())
		{
			device = matches.front();
		}
		else if (auto aux_id = Auxillaries::ParseAuxId(label); aux_id.has_value())
		{
			// The caller supplied an aux-id form ("Aux5" / "Aux 5" / "AuxB1") rather than the
			// device's friendly label - resolve it by the stable id so every variant works.
			device = m_DataHub->Devices.FindById(Auxillaries::AuxStableId(aux_id.value()));
		}

		if (!device)
		{
			LogWarning(Channel::Devices, std::format("CommandDispatcher: No device found with label '{}'", label));
			return CommandResult::DeviceNotFound;
		}

		const auto target = ActuationTarget(*m_DataHub, device);
		if (!target)
		{
			LogWarning(Channel::Devices, std::format("CommandDispatcher: The relay that drives '{}' is not known", DeviceLabel(device)));
			return CommandResult::DeviceNotFound;
		}

		const std::string what{ std::format("{} '{}'", ActionVerb(action), label) };
		return DispatchToCapable<Capabilities::DeviceActuator>(
			what,
			[&target, &action](Capabilities::DeviceActuator& actuator) { return actuator.ActuateDevice(target, ToActuationAction(action)); },
			CommandResult::NoSerialAdapter);
	}

	CommandDispatcher::CommandResult CommandDispatcher::SetPoolSetpoint(uint8_t temperature)
	{
		if ((temperature < SETPOINT_MIN_VALUE) || (temperature > SETPOINT_MAX_VALUE))
		{
			LogWarning(Channel::Devices, std::format("CommandDispatcher: Pool setpoint {} out of valid range [{}, {}]", static_cast<int>(temperature), static_cast<int>(SETPOINT_MIN_VALUE), static_cast<int>(SETPOINT_MAX_VALUE)));
			return CommandResult::InvalidValue;
		}

		LogInfo(Channel::Devices, std::format("CommandDispatcher: Setting pool setpoint to {}", temperature));
		return DispatchToCapable<Capabilities::SetpointController>(
			std::format("set the pool setpoint to {}", temperature),
			[&temperature](Capabilities::SetpointController& controller) { return controller.SetPoolSetpoint(temperature); },
			CommandResult::NoSerialAdapter);
	}

	CommandDispatcher::CommandResult CommandDispatcher::SetSpaSetpoint(uint8_t temperature)
	{
		if ((temperature < SETPOINT_MIN_VALUE) || (temperature > SETPOINT_MAX_VALUE))
		{
			LogWarning(Channel::Devices, std::format("CommandDispatcher: Spa setpoint {} out of valid range [{}, {}]", static_cast<int>(temperature), static_cast<int>(SETPOINT_MIN_VALUE), static_cast<int>(SETPOINT_MAX_VALUE)));
			return CommandResult::InvalidValue;
		}

		LogInfo(Channel::Devices, std::format("CommandDispatcher: Setting spa setpoint to {}", temperature));
		return DispatchToCapable<Capabilities::SetpointController>(
			std::format("set the spa setpoint to {}", temperature),
			[&temperature](Capabilities::SetpointController& controller) { return controller.SetSpaSetpoint(temperature); },
			CommandResult::NoSerialAdapter);
	}

	CommandDispatcher::CommandResult CommandDispatcher::SetChlorinatorPercentage(uint8_t percentage, Kernel::BodyOfWaterIds body)
	{
		if (percentage > 100)
		{
			LogWarning(Channel::Devices, std::format("CommandDispatcher: Invalid chlorinator percentage: {}", percentage));
			return CommandResult::InvalidValue;
		}

		// Pool and spa are INDEPENDENT setpoints on the panel, so only those two are addressable
		// here -- "Shared"/"Unknown" would have to guess a row, which is what this parameter
		// exists to stop.
		if ((body != Kernel::BodyOfWaterIds::Pool) && (body != Kernel::BodyOfWaterIds::Spa))
		{
			LogWarning(Channel::Devices, std::format("CommandDispatcher: Chlorinator output must target the pool or the spa, not {}", magic_enum::enum_name(body)));
			return CommandResult::InvalidValue;
		}

		LogInfo(Channel::Devices, std::format("CommandDispatcher: Setting {} chlorinator percentage to {}%", magic_enum::enum_name(body), percentage));
		const auto result = DispatchToCapable<Capabilities::ChlorinatorController>(
			std::format("set the {} chlorinator to {}%", magic_enum::enum_name(body), percentage),
			[&percentage, &body](Capabilities::ChlorinatorController& controller) { return controller.SetChlorinatorPercentage(percentage, body); },
			CommandResult::DeviceNotFound);

		// Write-through cache: on a successfully-queued set, optimistically update the SAME
		// configured-setpoint trait the Set-AquaPure menu scrape populates, so the dashboard
		// reflects the new target immediately rather than waiting for the next re-scrape. A later
		// scrape reconciles any device-side rounding.
		if (result == CommandResult::Success)
		{
			WriteThroughChlorinatorSetpoint(percentage, body);
		}

		return result;
	}

	void CommandDispatcher::WriteThroughChlorinatorSetpoint(uint8_t percentage, Kernel::BodyOfWaterIds body) const
	{
		if (!m_DataHub)
		{
			return;
		}

		using namespace Kernel::AuxillaryTraitsTypes;

		// Only update an EXISTING chlorinator: if the user can set it, the device is present
		// (the dashboard shows the control only when a chlorinator is discovered). When none
		// exists yet, the wire / menu-scrape path will create and populate it.
		auto chlorinators = m_DataHub->Chlorinators();
		if (chlorinators.empty())
		{
			return;
		}

		if (Kernel::BodyOfWaterIds::Spa == body)
		{
			chlorinators.front()->AuxillaryTraits.Set(ChlorinatorSpaSetpointTrait{}, percentage);
		}
		else
		{
			chlorinators.front()->AuxillaryTraits.Set(ChlorinatorPoolSetpointTrait{}, percentage);
		}

		LogDebug(Channel::Devices, std::format("CommandDispatcher: wrote chlorinator {} setpoint {}% through to cache", magic_enum::enum_name(body), percentage));

		// Whatever this body showed before (a value restored from the equipment cache, say), it is
		// now the value the user just chose rather than a "last known" one.
		m_DataHub->ConfirmChlorinatorSetpoint(body);

		// The panel has not applied this yet (10-20 s of menu walking): tell the stale-setpoint
		// detector that a wire/configured difference right now is expected.
		m_DataHub->NoteChlorinatorSetpointCommand();

		// A trait write announces nothing by itself, so an open dashboard (WebSocket) would keep
		// showing the old target until its next REST fetch -- the "still 75%, can't set 75"
		// symptom. Publish now (change-guarded), rather than waiting for the periodic sweep.
		m_DataHub->PublishChlorinatorStateIfChanged();
	}

	CommandDispatcher::CommandResult CommandDispatcher::SetChlorinatorBoost(bool enable)
	{
		LogInfo(Channel::Devices, std::format("CommandDispatcher: {} chlorinator boost", enable ? "Enabling" : "Disabling"));
		return DispatchToCapable<Capabilities::ChlorinatorController>(
			std::format("{} chlorinator boost", enable ? "enable" : "disable"),
			[&enable](Capabilities::ChlorinatorController& controller) { return controller.SetChlorinatorBoost(enable); },
			CommandResult::DeviceNotFound);
	}

	CommandDispatcher::CommandResult CommandDispatcher::SelectIAQPageButton(uint8_t button_index)
	{
		LogInfo(Channel::Devices, std::format("CommandDispatcher: Selecting IAQ page button index {}", static_cast<int>(button_index)));
		return DispatchToCapable<Capabilities::PageNavigator>(
			std::format("select page button {}", static_cast<int>(button_index)),
			[&button_index](Capabilities::PageNavigator& navigator) { return navigator.ActuatePageButton(button_index); },
			CommandResult::DeviceNotFound);
	}

	CommandDispatcher::CommandResult CommandDispatcher::SetCirculationMode(Kernel::CirculationModes mode)
	{
		return DispatchToCapable<Capabilities::CirculationController>(
			std::format("set circulation mode to {}", magic_enum::enum_name(mode)),
			[&mode](Capabilities::CirculationController& controller) { return controller.SetCirculationMode(mode); },
			CommandResult::NoSerialAdapter);
	}

	CommandDispatcher::CommandResult CommandDispatcher::SetHeaterMode(Kernel::BodyOfWaterIds heater_body, bool enable)
	{
		return DispatchToCapable<Capabilities::HeaterController>(
			std::format("{} {} heater", enable ? "enable" : "disable", magic_enum::enum_name(heater_body)),
			[&heater_body, &enable](Capabilities::HeaterController& controller) { return controller.SetHeaterMode(heater_body, enable); },
			CommandResult::NoSerialAdapter);
	}

	CommandDispatcher::CommandResult CommandDispatcher::CreateControllerProgram(const Scheduling::ControllerSchedule& program)
	{
		return DispatchToCapable<Capabilities::ControllerScheduleWriter>(
			std::format("create controller program for '{}'", program.target),
			[&program](Capabilities::ControllerScheduleWriter& writer) { return writer.CreateControllerProgram(program); },
			CommandResult::NoSerialAdapter);
	}

	CommandDispatcher::CommandResult CommandDispatcher::DeleteControllerProgram(const Scheduling::ControllerSchedule& program)
	{
		return DispatchToCapable<Capabilities::ControllerScheduleWriter>(
			std::format("delete controller program for '{}'", program.target),
			[&program](Capabilities::ControllerScheduleWriter& writer) { return writer.DeleteControllerProgram(program); },
			CommandResult::NoSerialAdapter);
	}

	CommandDispatcher::CommandResult CommandDispatcher::EditControllerProgram(const Scheduling::ControllerSchedule& existing, const Scheduling::ControllerSchedule& desired)
	{
		return DispatchToCapable<Capabilities::ControllerScheduleWriter>(
			std::format("edit controller program for '{}'", existing.target),
			[&existing, &desired](Capabilities::ControllerScheduleWriter& writer) { return writer.EditControllerProgram(existing, desired); },
			CommandResult::NoSerialAdapter);
	}

}
// namespace AqualinkAutomate::Devices
