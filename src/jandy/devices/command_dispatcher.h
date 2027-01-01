#pragma once

#include <algorithm>
#include <cstdint>
#include <format>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <boost/uuid/uuid.hpp>

#include <magic_enum/magic_enum.hpp>

#include "devices/capabilities/actuation_types.h"
#include "devices/capabilities/command_history.h"
#include "devices/command_routes.h"
#include "interfaces/icommanddispatcher.h"
#include "interfaces/idevice.h"
#include "kernel/command_tracker.h"
#include "kernel/data_hub.h"
#include "kernel/equipment_hub.h"
#include "kernel/auxillary_devices/auxillary_device.h"
#include "logging/logging.h"

namespace AqualinkAutomate::Devices
{

	class CommandDispatcher : public Interfaces::ICommandDispatcher
	{
	public:
		// Sane absolute bounds for a pool/spa water-temperature setpoint as it reaches the wire.
		//
		// The setpoint value arrives here already converted into the system's configured units
		// (Fahrenheit or Celsius) by the caller, so this guard must accommodate both: valid
		// Celsius setpoints (~4-40C) and valid Fahrenheit setpoints (~40-104F) both fall inside
		// [SETPOINT_MIN_VALUE, SETPOINT_MAX_VALUE]. The range deliberately rejects the 0 value
		// (sensor-unavailable sentinel) and anything above the maximum Fahrenheit setpoint so an
		// attacker-controlled HTTP/MQTT payload cannot push an absurd value onto the RS-485 bus.
		static constexpr uint8_t SETPOINT_MIN_VALUE{ 1 };
		static constexpr uint8_t SETPOINT_MAX_VALUE{ 104 };

		CommandDispatcher(std::shared_ptr<Kernel::DataHub> data_hub, std::shared_ptr<Kernel::EquipmentHub> equipment_hub, std::shared_ptr<Kernel::CommandTracker> command_tracker = nullptr);

		CommandResult ToggleByUuid(const boost::uuids::uuid& uuid) override;
		CommandResult ToggleByLabel(const std::string& label) override;
		CommandResult CommandByUuid(const boost::uuids::uuid& uuid, DeviceAction action) override;
		CommandResult CommandByLabel(const std::string& label, DeviceAction action) override;
		CommandResult SetPoolSetpoint(uint8_t temperature) override;
		CommandResult SetSpaSetpoint(uint8_t temperature) override;
		CommandResult SetChlorinatorPercentage(uint8_t percentage, Kernel::BodyOfWaterIds body) override;
		CommandResult SetChlorinatorBoost(bool enable) override;
		CommandResult SetCirculationMode(Kernel::CirculationModes mode) override;
		CommandResult SetHeaterMode(Kernel::BodyOfWaterIds heater_body, bool enable) override;
		CommandResult SetLightLevel(const boost::uuids::uuid& uuid, uint8_t percent) override;
		CommandResult SetLightPattern(const boost::uuids::uuid& uuid, std::string_view name) override;
		bool CanSetLight(const Kernel::LightDescription& light) const override;
		CommandResult ChangeChemistryController(const Kernel::ChemistryControllerChange& change) override;
		bool CanChangeChemistryController() const override;
		CommandResult ChangePanelSetPoint(Kernel::PanelSetPoint set_point, uint8_t degrees) override;
		bool CanChangePanelSetPoint(Kernel::PanelSetPoint set_point) const override;
		CommandResult SelectIAQPageButton(uint8_t button_index) override;
		CommandResult CreateControllerProgram(const Scheduling::ControllerSchedule& program) override;
		CommandResult DeleteControllerProgram(const Scheduling::ControllerSchedule& program) override;
		CommandResult EditControllerProgram(const Scheduling::ControllerSchedule& existing, const Scheduling::ControllerSchedule& desired) override;
		CommandResult ReadControllerPrograms() override;
		bool IsReadingControllerPrograms() const override;
		bool HasControllerProgramSource() const override;

	private:
		CommandResult SetLaminarPattern(const std::shared_ptr<Kernel::AuxillaryDevice>& light, std::string_view name);

		// Is any connected device of capability Cap present?
		template<typename Cap>
		bool HasCapable() const
		{
			bool found{ false };
			m_EquipmentHub->ForEachDevice([&found](Interfaces::IDevice& device)
			{
				found = found || (nullptr != dynamic_cast<Cap*>(&device));
			});
			return found;
		}

		// Dispatch a command to the connected controllers that advertise capability Cap,
		// fastest first (see command_routes.h), without those that the panel's revision does not
		// support, and FALLING BACK to the next when one cannot perform the action. This
		// routes the command to whichever controller can actually act: e.g. a real
		// (non-emulated) Serial Adapter outranks an emulated OneTouch but cannot transmit,
		// so it reports NotSupported and the OneTouch then gets its turn -- rather than the
		// command being silently swallowed by the higher-priority-but-passive device.
		//
		// `action` is invoked as action(Cap&) and returns a Capabilities::ActuationResult:
		//   Accepted     -> queued for the wire; return Success (stop).
		//   InvalidValue -> the request value is bad; no controller will accept it, stop.
		//   NotSupported / MappingFailed -> this controller cannot act; try the next.
		// When every capable controller declines (or none exist) the most informative
		// failure is returned: UnknownEquipmentType if any controller reported
		// MappingFailed (capable-but-couldn't-map THIS request), else `when_none` -- which
		// preserves the historical CommandResult codes the old MapActuationResult produced.
		// `command` describes the command and says what panel-reported state would prove it took
		// effect; an accepted command is handed to the CommandTracker.
		template<typename Cap, typename Fn>
		CommandResult DispatchToCapable(CommandKind kind, Kernel::CommandTracker::Request command, Fn&& action, CommandResult when_none) const
		{
			const std::string what{ command.description };

			if (const auto reason = ReasonToRefuse(); reason.has_value())
			{
				LogWarning(Logging::Channel::Devices, std::format("CommandDispatcher: Refusing to {}: {}", what, reason.value()));
				return CommandResult::NoSerialAdapter;
			}

			const std::string panel_revision{ m_DataHub ? m_DataHub->EquipmentVersions.FirmwareRevision() : std::string{} };
			std::vector<std::pair<RouteRank, Cap*>> candidates;

			m_EquipmentHub->ForEachDevice([&](Interfaces::IDevice& device)
			{
				if (auto* candidate = dynamic_cast<Cap*>(&device); nullptr != candidate)
				{
					auto priority = Capabilities::ActuationPriority::Lowest;
					if constexpr (requires { candidate->ControllerPriority(); })
					{
						priority = candidate->ControllerPriority();
					}
					if (const auto rank = RankOf(kind, device, priority, panel_revision); rank.has_value())
					{
						candidates.emplace_back(rank.value(), candidate);
					}
				}
			});

			if (candidates.empty())
			{
				LogWarning(Logging::Channel::Devices, std::format("CommandDispatcher: No connected controller can {}", what));
				return when_none;
			}

			// stable_sort keeps discovery order for ties.
			std::ranges::stable_sort(candidates, {}, &std::pair<RouteRank, Cap*>::first);

			bool any_mapping_failed{ false };
			bool any_busy{ false };

			for (auto& [rank, candidate] : candidates)
			{
				switch (action(*candidate))
				{
				case Capabilities::ActuationResult::Accepted:
					RecordAccepted(candidate, std::move(command));
					return CommandResult::Success;

				case Capabilities::ActuationResult::InvalidValue:
					RecordOnController(candidate, what, CommandResult::InvalidValue);
					return CommandResult::InvalidValue;

				case Capabilities::ActuationResult::MappingFailed:
					any_mapping_failed = true;
					break;

				case Capabilities::ActuationResult::Busy:
					any_busy = true;
					break;

				case Capabilities::ActuationResult::NotSupported:
					break;

				default:
					break;
				}
			}

			// Busy outranks MappingFailed: a controller that is merely busy right now is expected
			// to succeed on retry (once its in-flight goal finishes), which is a more useful and
			// more accurate signal to the caller than "no capable controller" -- even when another
			// candidate concurrently reported it could never map this particular request.
			if (any_busy)
			{
				LogInfo(Logging::Channel::Devices, std::format("CommandDispatcher: deferring '{}' -- a capable controller is still applying an earlier command (tried {})", what, candidates.size()));
				return CommandResult::Busy;
			}

			LogWarning(Logging::Channel::Devices, std::format("CommandDispatcher: No capable controller could {} (tried {})", what, candidates.size()));
			return any_mapping_failed ? CommandResult::UnknownEquipmentType : when_none;
		}

		// Record a dispatched command (and its outcome) on the controller that handled it,
		// when that controller keeps a CommandHistory. The candidate is reached through a
		// polymorphic capability pointer, so a dynamic_cast cross-cast finds the history
		// mixin on the same concrete device (nullptr for controllers without one).
		template<typename Cap>
		static void RecordOnController(Cap* controller, std::string_view what, CommandResult result)
		{
			if (auto* history = dynamic_cast<Capabilities::CommandHistory*>(controller); nullptr != history)
			{
				history->RecordCommand(std::string(what), std::string(magic_enum::enum_name(result)));
			}
		}

		template<typename Cap>
		void RecordAccepted(Cap* controller, Kernel::CommandTracker::Request command) const
		{
			const std::string what{ command.description };
			const auto command_id = m_CommandTracker->Track(std::move(command));

			if (auto* history = dynamic_cast<Capabilities::CommandHistory*>(controller); nullptr != history)
			{
				history->RecordTrackedCommand(what, std::string(magic_enum::enum_name(CommandResult::Success)), m_CommandTracker, command_id);
			}
		}

		// Why no controller can take a command now, or no value. In service mode, somebody can be at
		// work on the equipment, and the controller permits no operations.
		std::optional<std::string_view> ReasonToRefuse() const;

		// While the panel lets the heater cool down, handle a repeat of the command that switches this
		// equipment off. The panel gives no proof of a cooldown, so the first command can also be lost.
		// `repeat` thus sends it again on a route that sets a state, and returns false if there is
		// none. A key that toggles could cancel the first command, so then nothing is sent, and the
		// result is that of the first command. nullopt: no such cooldown, so send it as usual.
		std::optional<CommandResult> FollowHeaterCooldown(const Kernel::CommandTracker::Request& command, Kernel::DataHub::CooldownReason reason, const std::function<bool()>& repeat) const;

		// DispatchToCapable(), but only to controllers that set a state. False if none accepted it.
		template<typename Cap, typename Fn>
		bool DispatchToStateSetter(CommandKind kind, const Kernel::CommandTracker::Request& command, Fn&& action) const
		{
			bool found{ false };
			m_EquipmentHub->ForEachDevice([&found](Interfaces::IDevice& device)
			{
				const auto* candidate = dynamic_cast<Cap*>(&device);
				found = found || ((nullptr != candidate) && candidate->SetsState());
			});

			return found && (CommandResult::Success == DispatchToCapable<Cap>(
				kind,
				command,
				[&action](Cap& controller) { return controller.SetsState() ? action(controller) : Capabilities::ActuationResult::NotSupported; },
				CommandResult::NoSerialAdapter));
		}

		// The caller converts a setpoint to the unit of the panel, so the value has no meaning
		// before the app knows that unit.
		bool IsTemperatureUnitKnown() const;

		CommandResult CommandDevice(const std::shared_ptr<Kernel::AuxillaryDevice>& device, const std::string& label, DeviceAction action) const;

		// Optimistic write-through of a successfully-queued chlorinator % set into the configured
		// Pool-setpoint trait that the Set-AquaPure menu scrape also populates, so reads (the
		// dashboard) reflect the new target immediately. No-op when no chlorinator is discovered.
		void WriteThroughChlorinatorSetpoint(uint8_t percentage, Kernel::BodyOfWaterIds body) const;

	private:
		std::shared_ptr<Kernel::DataHub> m_DataHub;
		std::shared_ptr<Kernel::EquipmentHub> m_EquipmentHub;
		std::shared_ptr<Kernel::CommandTracker> m_CommandTracker;
	};

}
// namespace AqualinkAutomate::Devices
