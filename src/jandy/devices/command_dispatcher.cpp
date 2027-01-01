#include <algorithm>
#include <chrono>
#include <format>
#include <iterator>
#include <memory>
#include <optional>
#include <source_location>
#include <string>
#include <string_view>
#include <utility>

#include <boost/uuid/uuid_io.hpp>
#include <magic_enum/magic_enum.hpp>

#include "devices/capabilities/chemistry_controller_editor.h"
#include "devices/capabilities/chlorinator_controller.h"
#include "devices/capabilities/circulation_controller.h"
#include "devices/capabilities/controller_schedule_writer.h"
#include "devices/capabilities/device_actuator.h"
#include "devices/capabilities/heater_controller.h"
#include "devices/capabilities/laminar_controller.h"
#include "devices/capabilities/light_controller.h"
#include "devices/capabilities/page_navigator.h"
#include "devices/capabilities/panel_set_point_editor.h"
#include "devices/capabilities/setpoint_controller.h"
#include "auxillaries/jandy_auxillary_id.h"
#include "devices/command_dispatcher.h"
#include "devices/setpoint_evidence.h"
#include "kernel/auxillary_devices/light_description.h"
#include "kernel/auxillary_traits/auxillary_traits_helpers.h"
#include "kernel/auxillary_traits/auxillary_traits_types.h"
#include "kernel/device_graph/device_names.h"
#include "logging/logging.h"
#include "profiling/factories/profiling_unit_factory.h"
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

		// Let the tracker wait for a command that switches something off, while the heater cools down.
		void AllowForHeaterCooldown(Kernel::CommandTracker::Request& command, const std::shared_ptr<Kernel::DataHub>& data_hub, Kernel::DataHub::CooldownReason reason)
		{
			command.is_held_by_panel = [data_hub, reason]() { return data_hub->BeginHeaterCooldown(reason); };
			command.hold_detail = "the panel keeps the water moving after heating";
		}

		std::optional<uint8_t> ShownChlorinatorSetpoint(const Kernel::DataHub& data_hub, Kernel::BodyOfWaterIds body)
		{
			using namespace Kernel::AuxillaryTraitsTypes;
			const auto chlorinators = data_hub.Chlorinators();
			if (chlorinators.empty())
			{
				return std::nullopt;
			}

			const auto& traits = chlorinators.front()->AuxillaryTraits;
			return (Kernel::BodyOfWaterIds::Spa == body) ? traits.TryGet(ChlorinatorSpaSetpointTrait{}) : traits.TryGet(ChlorinatorPoolSetpointTrait{});
		}

		void ShowChlorinatorSetpoint(Kernel::DataHub& data_hub, Kernel::BodyOfWaterIds body, uint8_t percentage)
		{
			using namespace Kernel::AuxillaryTraitsTypes;
			const auto chlorinators = data_hub.Chlorinators();
			if (chlorinators.empty())
			{
				return;
			}

			auto& traits = chlorinators.front()->AuxillaryTraits;
			if (Kernel::BodyOfWaterIds::Spa == body)
			{
				traits.Set(ChlorinatorSpaSetpointTrait{}, percentage);
			}
			else
			{
				traits.Set(ChlorinatorPoolSetpointTrait{}, percentage);
			}
		}

		// Is the panel commanding the cell to this output while `body` is the active one? An idle cell
		// reads 0 whatever the target is, so 0 proves nothing.
		bool WireShowsChlorinatorOutput(const Kernel::DataHub& data_hub, uint8_t percentage, Kernel::BodyOfWaterIds body)
		{
			const auto bodies = data_hub.Bodies();
			const bool body_is_active = std::ranges::any_of(bodies, [body](const auto& candidate) { return candidate.IsActive() && (candidate.Id() == body); });
			const auto chlorinators = data_hub.Chlorinators();
			if ((0 == percentage) || !body_is_active || chlorinators.empty())
			{
				return false;
			}

			const auto generating = chlorinators.front()->AuxillaryTraits.TryGet(Kernel::AuxillaryTraitsTypes::GeneratingPercentageTrait{});
			return generating.has_value() && (static_cast<uint8_t>(generating.value()) == percentage);
		}
	}
	// unnamed namespace

	CommandDispatcher::CommandDispatcher(std::shared_ptr<Kernel::DataHub> data_hub, std::shared_ptr<Kernel::EquipmentHub> equipment_hub, std::shared_ptr<Kernel::CommandTracker> command_tracker)
		: m_DataHub(std::move(data_hub))
		, m_EquipmentHub(std::move(equipment_hub))
		, m_CommandTracker((nullptr != command_tracker) ? std::move(command_tracker) : std::make_shared<Kernel::CommandTracker>())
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

		return CommandDevice(device, DeviceLabel(device), action);
	}

	CommandDispatcher::CommandResult CommandDispatcher::CommandByLabel(const std::string& label, DeviceAction action)
	{
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("CommandDispatcher::CommandByLabel", std::source_location::current());

		if (Kernel::IsSharedAuxillaryName(m_DataHub->Devices, label))
		{
			LogWarning(Channel::Devices, std::format("CommandDispatcher: More than one auxiliary has the name '{}', so nothing is switched", label));
			return CommandResult::AmbiguousName;
		}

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

		return CommandDevice(device, label, action);
	}

	std::optional<std::string_view> CommandDispatcher::ReasonToRefuse() const
	{
		if (!m_DataHub)
		{
			return std::nullopt;
		}
		if (Kernel::EquipmentMode::Normal != m_DataHub->Mode())
		{
			return "the controller is in service mode or timeout mode";
		}
		if (m_DataHub->RepliesPausedFor.has_value())
		{
			return "the app sends no commands at this time, because its replies reached the panel too late";
		}
		return std::nullopt;
	}

	bool CommandDispatcher::IsTemperatureUnitKnown() const
	{
		if (!m_DataHub || m_DataHub->IsSystemTemperatureUnitKnown())
		{
			return true;
		}

		LogWarning(Channel::Devices, "CommandDispatcher: Refusing to set a temperature: the panel has not yet shown if it uses Celsius or Fahrenheit");
		return false;
	}

	CommandDispatcher::CommandResult CommandDispatcher::CommandDevice(const std::shared_ptr<Kernel::AuxillaryDevice>& device, const std::string& label, DeviceAction action) const
	{
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("CommandDispatcher::CommandDevice", std::source_location::current());

		using Kernel::AuxillaryTraitsTypes::ReportedOnState;

		const auto target = ActuationTarget(*m_DataHub, device);
		if (!target)
		{
			LogWarning(Channel::Devices, std::format("CommandDispatcher: The relay that drives '{}' is not known", DeviceLabel(device)));
			return CommandResult::DeviceNotFound;
		}

		// A toggle is proven by the opposite of the state it started from, so that must be known now.
		std::optional<bool> expected;
		switch (action)
		{
		case DeviceAction::On:
			expected = true;
			break;

		case DeviceAction::Off:
			expected = false;
			break;

		default:
			if (const auto before = ReportedOnState(*target); before.has_value())
			{
				expected = !before.value();
			}
			break;
		}

		Kernel::CommandTracker::Request command;
		command.description = std::format("{} '{}'", ActionVerb(action), label);
		command.target = std::format("device:{}", boost::uuids::to_string(device->Id()));
		if (expected.has_value())
		{
			command.evidence = [weak_target = std::weak_ptr(target), expected](std::chrono::system_clock::time_point) -> bool
			{
				const auto target = weak_target.lock();
				return (nullptr != target) && (ReportedOnState(*target) == expected);
			};
		}

		const bool is_filter_pump = std::ranges::contains(m_DataHub->FilterPumps(), target);
		if (is_filter_pump && (false == expected))
		{
			m_DataHub->NoteFilterPumpCommandedOff();

			// With separate equipment, the spa pump has the part that spa mode has on other panels.
			const auto reason = (target == m_DataHub->BodyPump(Kernel::BodyOfWaterIds::Spa)) ? Kernel::DataHub::CooldownReason::SpaModeOff : Kernel::DataHub::CooldownReason::FilterPumpOff;
			AllowForHeaterCooldown(command, m_DataHub, reason);
			// Off, and not Toggle: the panel reports the pump as on although it was switched off.
			const auto repeat = [&]()
			{
				return DispatchToStateSetter<Capabilities::DeviceActuator>(CommandKind::SwitchAuxillary, command,
					[&target](Capabilities::DeviceActuator& actuator) { return actuator.ActuateDevice(target, Capabilities::ActuationAction::Off); });
			};
			if (const auto result = FollowHeaterCooldown(command, reason, repeat); result.has_value())
			{
				return result.value();
			}
		}

		const auto result = DispatchToCapable<Capabilities::DeviceActuator>(
			CommandKind::SwitchAuxillary,
			std::move(command),
			[&target, &action](Capabilities::DeviceActuator& actuator) { return actuator.ActuateDevice(target, ToActuationAction(action)); },
			CommandResult::NoSerialAdapter);

		if (is_filter_pump && (true == expected) && (CommandResult::Success == result))
		{
			m_DataHub->NoteFilterPumpCommandedOn();
		}

		// The menus find an auxiliary only by its name, so they refuse one whose name is shared.
		if ((CommandResult::UnknownEquipmentType == result) && Kernel::IsSharedAuxillaryName(m_DataHub->Devices, DeviceLabel(target)))
		{
			return CommandResult::AmbiguousName;
		}
		return result;
	}

	std::optional<CommandDispatcher::CommandResult> CommandDispatcher::FollowHeaterCooldown(const Kernel::CommandTracker::Request& command, Kernel::DataHub::CooldownReason reason, const std::function<bool()>& repeat) const
	{
		if (ReasonToRefuse().has_value() || (m_DataHub->HeaterCooldown() != reason))
		{
			return std::nullopt;
		}

		if (repeat())
		{
			return CommandResult::Success;
		}

		LogInfo(Channel::Devices, std::format("CommandDispatcher: Not sending '{}': the panel does this when the heater is cool", command.description));

		if (!m_CommandTracker->Resume(command.target))
		{
			// Somebody else switched it off. There is nothing to send, so go directly to the wait.
			m_CommandTracker->NotifySent(m_CommandTracker->Track(command));
		}
		return CommandResult::Success;
	}

	CommandDispatcher::CommandResult CommandDispatcher::SetPoolSetpoint(uint8_t temperature)
	{
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("CommandDispatcher::SetPoolSetpoint", std::source_location::current());

		if ((temperature < SETPOINT_MIN_VALUE) || (temperature > SETPOINT_MAX_VALUE))
		{
			LogWarning(Channel::Devices, std::format("CommandDispatcher: Pool setpoint {} out of valid range [{}, {}]", static_cast<int>(temperature), static_cast<int>(SETPOINT_MIN_VALUE), static_cast<int>(SETPOINT_MAX_VALUE)));
			return CommandResult::InvalidValue;
		}

		if (!IsTemperatureUnitKnown())
		{
			return CommandResult::NoSerialAdapter;
		}

		LogInfo(Channel::Devices, std::format("CommandDispatcher: Setting pool setpoint to {}", temperature));
		return DispatchToCapable<Capabilities::SetpointController>(
			CommandKind::SetTemperature,
			Kernel::CommandTracker::Request{
				.description = std::format("set the pool setpoint to {}", temperature),
				.target = "setpoint:pool",
				.evidence = [data_hub = m_DataHub, temperature](std::chrono::system_clock::time_point since)
				{
					return SetpointReported(*data_hub, Kernel::BodyOfWaterIds::Pool, temperature, since);
				},
				.evidence_only_after_sent = true },
			[&temperature](Capabilities::SetpointController& controller) { return controller.SetPoolSetpoint(temperature); },
			CommandResult::NoSerialAdapter);
	}

	CommandDispatcher::CommandResult CommandDispatcher::SetSpaSetpoint(uint8_t temperature)
	{
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("CommandDispatcher::SetSpaSetpoint", std::source_location::current());

		if ((temperature < SETPOINT_MIN_VALUE) || (temperature > SETPOINT_MAX_VALUE))
		{
			LogWarning(Channel::Devices, std::format("CommandDispatcher: Spa setpoint {} out of valid range [{}, {}]", static_cast<int>(temperature), static_cast<int>(SETPOINT_MIN_VALUE), static_cast<int>(SETPOINT_MAX_VALUE)));
			return CommandResult::InvalidValue;
		}

		if (!IsTemperatureUnitKnown())
		{
			return CommandResult::NoSerialAdapter;
		}

		LogInfo(Channel::Devices, std::format("CommandDispatcher: Setting spa setpoint to {}", temperature));
		return DispatchToCapable<Capabilities::SetpointController>(
			CommandKind::SetTemperature,
			Kernel::CommandTracker::Request{
				.description = std::format("set the spa setpoint to {}", temperature),
				.target = "setpoint:spa",
				.evidence = [data_hub = m_DataHub, temperature](std::chrono::system_clock::time_point since)
				{
					return SetpointReported(*data_hub, Kernel::BodyOfWaterIds::Spa, temperature, since);
				},
				.evidence_only_after_sent = true },
			[&temperature](Capabilities::SetpointController& controller) { return controller.SetSpaSetpoint(temperature); },
			CommandResult::NoSerialAdapter);
	}

	CommandDispatcher::CommandResult CommandDispatcher::SetChlorinatorPercentage(uint8_t percentage, Kernel::BodyOfWaterIds body)
	{
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("CommandDispatcher::SetChlorinatorPercentage", std::source_location::current());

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
		const auto shown_before = (nullptr == m_DataHub) ? std::nullopt : ShownChlorinatorSetpoint(*m_DataHub, body);
		const auto result = DispatchToCapable<Capabilities::ChlorinatorController>(
			CommandKind::SetChlorinator,
			Kernel::CommandTracker::Request{
				.description = std::format("set the {} chlorinator to {}%", magic_enum::enum_name(body), percentage),
				.target = std::format("chlorinator:{}", magic_enum::enum_name(body)),
				.evidence = [data_hub = m_DataHub, percentage, body](std::chrono::system_clock::time_point since)
				{
					return data_hub->ChlorinatorSetpointReportedSince(body, percentage, since)
						|| WireShowsChlorinatorOutput(*data_hub, percentage, body);
				},
				.evidence_only_after_sent = true,
				.on_failed = [data_hub = m_DataHub, percentage, body, shown_before]()
				{
					data_hub->ForgetExpectedChlorinatorSetpoint(body, percentage);

					// The panel can have reported another value since, which is then the right one.
					if (shown_before.has_value() && (ShownChlorinatorSetpoint(*data_hub, body) == percentage))
					{
						ShowChlorinatorSetpoint(*data_hub, body, shown_before.value());
						data_hub->PublishChlorinatorStateIfChanged();
					}
					data_hub->RequestChlorinatorSetpointRefresh();
				} },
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

		ShowChlorinatorSetpoint(*m_DataHub, body, percentage);

		LogDebug(Channel::Devices, [&] { return std::format("CommandDispatcher: wrote chlorinator {} setpoint {}% through to cache", magic_enum::enum_name(body), percentage); });

		// Whatever this body showed before (a value restored from the equipment cache, say), it is
		// now the value the user just chose rather than a "last known" one.
		m_DataHub->ConfirmChlorinatorSetpoint(body);

		// The panel has not applied this yet (10-20 s of menu walking): tell the stale-setpoint
		// detector that a wire/configured difference right now is expected.
		m_DataHub->NoteChlorinatorSetpointCommand();
		m_DataHub->ExpectChlorinatorSetpoint(body, percentage);

		// A trait write announces nothing by itself, so an open dashboard (WebSocket) would keep
		// showing the old target until its next REST fetch -- the "still 75%, can't set 75"
		// symptom. Publish now (change-guarded), rather than waiting for the periodic sweep.
		m_DataHub->PublishChlorinatorStateIfChanged();
	}

	CommandDispatcher::CommandResult CommandDispatcher::SetChlorinatorBoost(bool enable)
	{
		LogInfo(Channel::Devices, std::format("CommandDispatcher: {} chlorinator boost", enable ? "Enabling" : "Disabling"));
		return DispatchToCapable<Capabilities::ChlorinatorController>(
			CommandKind::BoostChlorinator,
			Kernel::CommandTracker::Request{
				.description = std::format("{} chlorinator boost", enable ? "enable" : "disable"),
				.target = "chlorinator:boost",
				.evidence = [data_hub = m_DataHub, enable](std::chrono::system_clock::time_point)
				{
					const auto chlorinators = data_hub->Chlorinators();
					return !chlorinators.empty()
						&& (chlorinators.front()->AuxillaryTraits.TryGet(Kernel::AuxillaryTraitsTypes::BoostModeTrait{}) == (enable ? Kernel::ChlorinatorBoostModes::Boost : Kernel::ChlorinatorBoostModes::Off));
				} },
			[&enable](Capabilities::ChlorinatorController& controller) { return controller.SetChlorinatorBoost(enable); },
			CommandResult::DeviceNotFound);
	}

	bool CommandDispatcher::CanSetLight(const Kernel::LightDescription& light) const
	{
		if (!light.IsSettable())
		{
			return false;
		}

		bool found{ false };
		m_EquipmentHub->ForEachDevice([&found, &light](Interfaces::IDevice& device)
			{
				if (Kernel::LightTypes::Laminar == light.Type)
				{
					const auto* controller = dynamic_cast<const Capabilities::LaminarController*>(&device);
					found = found || ((nullptr != controller) && controller->CanSetLaminarPattern());
				}
				else
				{
					const auto* controller = dynamic_cast<const Capabilities::LightController*>(&device);
					found = found || ((nullptr != controller) && controller->CanSetLights());
				}
			});
		return found;
	}

	CommandDispatcher::CommandResult CommandDispatcher::SetLightLevel(const boost::uuids::uuid& uuid, uint8_t percent)
	{
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("CommandDispatcher::SetLightLevel", std::source_location::current());

		constexpr uint8_t MAXIMUM_PERCENT{ 100 };

		const auto light = m_DataHub->Devices.FindById(uuid);
		if (!light)
		{
			return CommandResult::DeviceNotFound;
		}
		const auto description = light->AuxillaryTraits.TryGet(Kernel::AuxillaryTraitsTypes::LightDescriptionTrait{});
		if (!description.has_value() || (Kernel::LightTypes::Dimmer != description->Type))
		{
			return CommandResult::UnknownEquipmentType;
		}
		if (MAXIMUM_PERCENT < percent)
		{
			return CommandResult::InvalidValue;
		}

		return DispatchToCapable<Capabilities::LightController>(
			CommandKind::SetLight,
			Kernel::CommandTracker::Request{
				.description = std::format("set '{}' to {}%", DeviceLabel(light), percent),
				.target = std::format("device:{}", boost::uuids::to_string(uuid)),
				.evidence = [weak_light = std::weak_ptr(light), percent](std::chrono::system_clock::time_point)
				{
					const auto light = weak_light.lock();
					const auto now = (nullptr != light) ? light->AuxillaryTraits.TryGet(Kernel::AuxillaryTraitsTypes::LightDescriptionTrait{}) : std::nullopt;
					return now.has_value() && (now->BrightnessPercent == percent);
				},
				.evidence_only_after_sent = true },
			[&](Capabilities::LightController& controller) { return controller.SetLightLevel(light, percent); },
			CommandResult::NoSerialAdapter);
	}

	CommandDispatcher::CommandResult CommandDispatcher::SetLightPattern(const boost::uuids::uuid& uuid, std::string_view name)
	{
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("CommandDispatcher::SetLightPattern", std::source_location::current());

		const auto light = m_DataHub->Devices.FindById(uuid);
		if (!light)
		{
			return CommandResult::DeviceNotFound;
		}
		const auto description = light->AuxillaryTraits.TryGet(Kernel::AuxillaryTraitsTypes::LightDescriptionTrait{});
		if (description.has_value() && (Kernel::LightTypes::Laminar == description->Type))
		{
			return SetLaminarPattern(light, name);
		}
		if (!description.has_value() || !description->Model.has_value() || !description->HasPatterns)
		{
			return CommandResult::UnknownEquipmentType;
		}

		const auto colours = Kernel::ColoursOf(description->Model.value());
		const auto colour = std::ranges::find(colours, name);
		if (colours.end() == colour)
		{
			return CommandResult::InvalidValue;
		}
		const auto position = static_cast<uint8_t>(std::distance(colours.begin(), colour) + 1);

		return DispatchToCapable<Capabilities::LightController>(
			CommandKind::SetLight,
			Kernel::CommandTracker::Request{
				.description = std::format("set '{}' to the colour {}", DeviceLabel(light), name),
				.target = std::format("device:{}", boost::uuids::to_string(uuid)),
				// The panel reports only that the light is on, and not its colour.
				.evidence = [weak_light = std::weak_ptr(light)](std::chrono::system_clock::time_point)
				{
					const auto light = weak_light.lock();
					return (nullptr != light) && (Kernel::AuxillaryTraitsTypes::ReportedOnState(*light) == true);
				},
				.evidence_only_after_sent = true },
			[&](Capabilities::LightController& controller) { return controller.SetLightColour(light, position); },
			CommandResult::NoSerialAdapter);
	}

	CommandDispatcher::CommandResult CommandDispatcher::SetLaminarPattern(const std::shared_ptr<Kernel::AuxillaryDevice>& light, std::string_view name)
	{
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("CommandDispatcher::SetLaminarPattern", std::source_location::current());

		const auto pattern = magic_enum::enum_cast<Kernel::LightPatterns>(name);
		if (!pattern.has_value())
		{
			return CommandResult::InvalidValue;
		}

		const auto shows_pattern = [weak_light = std::weak_ptr(light), pattern]()
		{
			const auto light = weak_light.lock();
			const auto now = (nullptr != light) ? light->AuxillaryTraits.TryGet(Kernel::AuxillaryTraitsTypes::LightDescriptionTrait{}) : std::nullopt;
			return now.has_value() && (now->Pattern == pattern);
		};

		// The panel switches the lights off and on for each selection, so do not select the same pattern
		// again. NoPulse is also what the controller shows while the lights are off.
		const bool is_done = shows_pattern() && (Kernel::LightPatterns::NoPulse != pattern);

		return DispatchToCapable<Capabilities::LaminarController>(
			CommandKind::SetLaminarPattern,
			Kernel::CommandTracker::Request{
				.description = std::format("set '{}' to {}", DeviceLabel(light), name),
				.target = std::format("device:{}", boost::uuids::to_string(light->Id())),
				.evidence = [shows_pattern](std::chrono::system_clock::time_point) { return shows_pattern(); },
				.evidence_only_after_sent = !is_done },
			[&](Capabilities::LaminarController& controller)
			{
				return is_done ? Capabilities::ActuationResult::Accepted : controller.SetLaminarPattern(pattern.value());
			},
			CommandResult::NoSerialAdapter);
	}

	bool CommandDispatcher::CanChangeChemistryController() const
	{
		bool found{ false };
		m_EquipmentHub->ForEachDevice([&found](Interfaces::IDevice& device)
			{
				const auto* controller = dynamic_cast<const Capabilities::ChemistryControllerEditor*>(&device);
				found = found || ((nullptr != controller) && controller->CanChangeChemistryController());
			});
		return found;
	}

	CommandDispatcher::CommandResult CommandDispatcher::ChangeChemistryController(const Kernel::ChemistryControllerChange& change)
	{
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("CommandDispatcher::ChangeChemistryController", std::source_location::current());

		const auto& settings = m_DataHub->ChemistryController();
		if (!Kernel::IsPossible(change) || (settings.has_value() && !Kernel::KeepsTargetBetweenAlerts(Kernel::PresentValues(settings.value()), change)))
		{
			return CommandResult::InvalidValue;
		}

		return DispatchToCapable<Capabilities::ChemistryControllerEditor>(
			CommandKind::ChangeChemistryController,
			Kernel::CommandTracker::Request{
				.description = std::format("change the ChemLink: {}", Kernel::Describe(change)),
				.target = "chemistry:controller",
				// After a change, the panel writes all the settings to the ChemLink, and the app reads that.
				.evidence = [data_hub = m_DataHub, change](std::chrono::system_clock::time_point)
				{
					const auto& settings = data_hub->ChemistryController();
					return settings.has_value() && Kernel::IsReported(settings.value(), change);
				},
				.evidence_only_after_sent = true },
			[&change](Capabilities::ChemistryControllerEditor& controller) { return controller.ChangeChemistryController(change); },
			CommandResult::DeviceNotFound);
	}

	bool CommandDispatcher::CanChangePanelSetPoint(Kernel::PanelSetPoint set_point) const
	{
		if (!Kernel::RangeOf(set_point, *m_DataHub).has_value())
		{
			return false;
		}

		bool found{ false };
		m_EquipmentHub->ForEachDevice([&found, set_point](Interfaces::IDevice& device)
			{
				const auto* controller = dynamic_cast<const Capabilities::PanelSetPointEditor*>(&device);
				found = found || ((nullptr != controller) && controller->CanChangePanelSetPoint(set_point));
			});
		return found;
	}

	CommandDispatcher::CommandResult CommandDispatcher::ChangePanelSetPoint(Kernel::PanelSetPoint set_point, uint8_t degrees)
	{
		const auto range = Kernel::RangeOf(set_point, *m_DataHub);
		if (!range.has_value())
		{
			return m_DataHub->IsSystemTemperatureUnitKnown() ? CommandResult::DeviceNotFound : CommandResult::NoSerialAdapter;
		}
		if (!range->Contains(degrees))
		{
			LogWarning(Channel::Devices, std::format("CommandDispatcher: The panel does not accept {} for the {} set point, only {} to {}", degrees, magic_enum::enum_name(set_point), range->lowest, range->highest));
			return CommandResult::InvalidValue;
		}

		const bool is_freeze = (Kernel::PanelSetPoint::FreezeProtection == set_point);
		return DispatchToCapable<Capabilities::PanelSetPointEditor>(
			is_freeze ? CommandKind::ChangeFreezeSetPoint : CommandKind::ChangeSecondSetPoint,
			Kernel::CommandTracker::Request{
				.description = std::format("set the {} to {}", is_freeze ? "freeze protection set point" : "second pool set point", degrees),
				.target = is_freeze ? "setpoint:freeze_protect" : "setpoint:pool_2",
				.evidence = [data_hub = m_DataHub, set_point, degrees](std::chrono::system_clock::time_point since)
				{
					return PanelSetPointReported(*data_hub, set_point, degrees, since);
				},
				.evidence_only_after_sent = true },
			[set_point, degrees](Capabilities::PanelSetPointEditor& controller) { return controller.ChangePanelSetPoint(set_point, degrees); },
			CommandResult::DeviceNotFound);
	}

	CommandDispatcher::CommandResult CommandDispatcher::SelectIAQPageButton(uint8_t button_index)
	{
		LogInfo(Channel::Devices, std::format("CommandDispatcher: Selecting IAQ page button index {}", static_cast<int>(button_index)));
		return DispatchToCapable<Capabilities::PageNavigator>(
			CommandKind::PressPageButton,
			Kernel::CommandTracker::Request{ .description = std::format("select page button {}", static_cast<int>(button_index)) },
			[&button_index](Capabilities::PageNavigator& navigator) { return navigator.ActuatePageButton(button_index); },
			CommandResult::DeviceNotFound);
	}

	CommandDispatcher::CommandResult CommandDispatcher::SetCirculationMode(Kernel::CirculationModes mode)
	{
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("CommandDispatcher::SetCirculationMode", std::source_location::current());

		Kernel::CommandTracker::Request command{
			.description = std::format("set circulation mode to {}", magic_enum::enum_name(mode)),
			.target = "circulation",
			.evidence = [data_hub = m_DataHub, mode](std::chrono::system_clock::time_point since)
			{
				const auto reported_at = data_hub->CirculationModeReportedAt();
				return reported_at.has_value() && (reported_at.value() >= since) && (data_hub->CirculationMode == mode);
			} };

		if (Kernel::CirculationModes::Pool == mode)
		{
			AllowForHeaterCooldown(command, m_DataHub, Kernel::DataHub::CooldownReason::SpaModeOff);
			const auto repeat = [&]()
			{
				return DispatchToStateSetter<Capabilities::CirculationController>(CommandKind::SetCirculation, command,
					[mode](Capabilities::CirculationController& controller) { return controller.SetCirculationMode(mode); });
			};
			if (const auto result = FollowHeaterCooldown(command, Kernel::DataHub::CooldownReason::SpaModeOff, repeat); result.has_value())
			{
				return result.value();
			}
		}

		const auto result = DispatchToCapable<Capabilities::CirculationController>(
			CommandKind::SetCirculation,
			std::move(command),
			[&mode](Capabilities::CirculationController& controller) { return controller.SetCirculationMode(mode); },
			CommandResult::NoSerialAdapter);

		if ((Kernel::CirculationModes::Pool != mode) && (CommandResult::Success == result))
		{
			m_DataHub->NoteFilterPumpCommandedOn();
		}
		return result;
	}

	CommandDispatcher::CommandResult CommandDispatcher::SetHeaterMode(Kernel::BodyOfWaterIds heater_body, bool enable)
	{
		return DispatchToCapable<Capabilities::HeaterController>(
			CommandKind::SwitchHeater,
			Kernel::CommandTracker::Request{
				.description = std::format("{} {} heater", enable ? "enable" : "disable", magic_enum::enum_name(heater_body)),
				.target = std::format("heater:{}", magic_enum::enum_name(heater_body)),
				.evidence = [data_hub = m_DataHub, heater_body, enable](std::chrono::system_clock::time_point)
				{
					const auto heaters = data_hub->Heaters();
					return std::ranges::any_of(heaters, [heater_body, enable](const auto& heater)
						{
							return (heater->AuxillaryTraits.TryGet(Kernel::AuxillaryTraitsTypes::BodyOfWaterTrait{}) == heater_body)
								&& (Kernel::AuxillaryTraitsTypes::ReportedOnState(*heater) == enable);
						});
				} },
			[&heater_body, &enable](Capabilities::HeaterController& controller) { return controller.SetHeaterMode(heater_body, enable); },
			CommandResult::NoSerialAdapter);
	}

	CommandDispatcher::CommandResult CommandDispatcher::CreateControllerProgram(const Scheduling::ControllerSchedule& program)
	{
		// The panel lists the equipment only by name.
		if ((nullptr != m_DataHub) && Kernel::IsSharedAuxillaryName(m_DataHub->Devices, program.target))
		{
			LogWarning(Channel::Devices, std::format("CommandDispatcher: More than one auxiliary has the name '{}', so no program is made", program.target));
			return CommandResult::AmbiguousName;
		}

		return DispatchToCapable<Capabilities::ControllerScheduleWriter>(
			CommandKind::WriteProgram,
			Kernel::CommandTracker::Request{ .description = std::format("create controller program for '{}'", program.target), .sent_is_confirmation = true },
			[&program](Capabilities::ControllerScheduleWriter& writer) { return writer.CreateControllerProgram(program); },
			CommandResult::NoSerialAdapter);
	}

	CommandDispatcher::CommandResult CommandDispatcher::DeleteControllerProgram(const Scheduling::ControllerSchedule& program)
	{
		return DispatchToCapable<Capabilities::ControllerScheduleWriter>(
			CommandKind::WriteProgram,
			Kernel::CommandTracker::Request{ .description = std::format("delete controller program for '{}'", program.target), .sent_is_confirmation = true },
			[&program](Capabilities::ControllerScheduleWriter& writer) { return writer.DeleteControllerProgram(program); },
			CommandResult::NoSerialAdapter);
	}

	CommandDispatcher::CommandResult CommandDispatcher::EditControllerProgram(const Scheduling::ControllerSchedule& existing, const Scheduling::ControllerSchedule& desired)
	{
		return DispatchToCapable<Capabilities::ControllerScheduleWriter>(
			CommandKind::WriteProgram,
			Kernel::CommandTracker::Request{ .description = std::format("edit controller program for '{}'", existing.target), .sent_is_confirmation = true },
			[&existing, &desired](Capabilities::ControllerScheduleWriter& writer) { return writer.EditControllerProgram(existing, desired); },
			CommandResult::NoSerialAdapter);
	}

	CommandDispatcher::CommandResult CommandDispatcher::ReadControllerPrograms()
	{
		return DispatchToCapable<Capabilities::ControllerScheduleWriter>(
			CommandKind::ReadProgram,
			Kernel::CommandTracker::Request{ .description = "read controller programs", .sent_is_confirmation = true },
			[](Capabilities::ControllerScheduleWriter& reader) { return reader.ReadControllerPrograms(); },
			CommandResult::NoSerialAdapter);
	}

	bool CommandDispatcher::IsReadingControllerPrograms() const
	{
		bool is_reading{ false };
		m_EquipmentHub->ForEachDevice([&is_reading](Interfaces::IDevice& device)
		{
			const auto* panel = dynamic_cast<const Capabilities::ControllerScheduleWriter*>(&device);
			is_reading = is_reading || ((nullptr != panel) && panel->IsReadingControllerPrograms());
		});
		return is_reading;
	}

	bool CommandDispatcher::HasControllerProgramSource() const
	{
		return HasCapable<Capabilities::ControllerScheduleWriter>();
	}

}
// namespace AqualinkAutomate::Devices
