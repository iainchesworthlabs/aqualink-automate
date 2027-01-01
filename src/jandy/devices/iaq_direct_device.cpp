#include <algorithm>
#include <array>
#include <format>
#include <functional>
#include <optional>
#include <source_location>
#include <string>
#include <utility>
#include <vector>

#include <magic_enum/magic_enum.hpp>

#include "devices/command_routes.h"
#include "startup/jandy_panel_features.h"
#include "devices/iaq_direct_device.h"
#include "devices/setpoint_evidence.h"
#include "devices/jandy_device_id.h"
#include "formatters/jandy_device_formatters.h"
#include "auxillaries/jandy_auxillary_id.h"
#include "auxillaries/jandy_auxillary_traits_types.h"
#include "kernel/auxillary_devices/heater_status.h"
#include "kernel/auxillary_traits/auxillary_traits_helpers.h"
#include "kernel/auxillary_traits/auxillary_traits_types.h"
#include "kernel/data_hub.h"
#include "logging/logging.h"
#include "messages/iaq/iaq_message_control_data_response.h"
#include "messages/jandy_message_ids.h"
#include "profiling/factories/profiling_unit_factory.h"

using namespace AqualinkAutomate::Logging;

namespace AqualinkAutomate::Devices
{

	namespace
	{
		// Heartbeat replies. The controller sends its status only if the first byte is 0x1F or 0x3F.
		// A real module on a REV T panel sends 0x1F. AqualinkD sends 0x3F to ask for a turn.
		constexpr uint8_t PRESENT{ 0x1F };
		constexpr uint8_t PRESENT_WITH_COMMAND{ 0x3F };
		constexpr uint8_t ASK_WHICH_CHANGES{ 0x02 };
		constexpr uint8_t SEND_MAIN_STATUS{ 0x08 };
		constexpr uint8_t SEND_AUX_STATUS{ 0x18 };
		constexpr uint8_t GIVE_ME_A_TURN{ 0x20 };
		// Never send 0x80. On a Rev T.0.1 controller it can turn heaters on again.

		constexpr uint8_t NOTHING{ 0x00 };

		// Messages to 0xA0-0xA3 that the app does not decode. A real module acknowledges the first
		// group with their own command byte, and answers the second group with a long message.
		constexpr uint8_t INIT_NAME{ 0x50 };
		constexpr uint8_t INIT_FLAG_52{ 0x52 };
		constexpr uint8_t INIT_FLAG_59{ 0x59 };
		constexpr uint8_t INIT_CONFIG{ 0x61 };
		constexpr uint8_t QUERY_FIRMWARE{ 0x55 };
		constexpr uint8_t QUERY_CHANGES{ 0x58 };

		// Sent to the page half: a list of items that changed, or a report at a fixed interval.
		constexpr uint8_t REPORT{ 0x60 };
		constexpr uint8_t REPORT_OF_CHANGES{ 0x02 };

		// One bit for each of the 35 devices that the panel can report.
		constexpr std::array<uint8_t, 5> ALL_DEVICES{ 0xFF, 0xFF, 0xFF, 0xFF, 0x07 };

		// Command IDs. The first ones are also the field IDs of MainStatus.
		constexpr uint8_t ID_PUMP{ 0x00 };
		constexpr uint8_t ID_POOL_HEATER{ 0x01 };
		constexpr uint8_t ID_SPA_MODE{ 0x02 };
		constexpr uint8_t ID_SPA_HEATER{ 0x03 };
		constexpr uint8_t ID_SOLAR_HEATER{ 0x04 };
		constexpr uint8_t ID_POOL_SETPOINT{ 0x05 };
		constexpr uint8_t ID_SPA_SETPOINT{ 0x06 };
		constexpr uint8_t ID_ONLY_SECOND_SETPOINT{ 0x05 };   // on a panel with one body of water
		constexpr uint8_t ID_ONLY_FIRST_SETPOINT{ 0x06 };
		constexpr uint8_t ID_BEFORE_AUX_1{ 0x20 };
		constexpr uint8_t ID_REFRESH{ 0x41 };

		constexpr uint8_t HALF_OFFSET{ 0xA0 - 0x30 };
		constexpr uint8_t PAGE_HALVES_BEGIN{ 0x30 };
		constexpr uint8_t PAGE_HALVES_END{ 0x34 };

		bool IsAuxiliary(uint8_t id)
		{
			return ID_BEFORE_AUX_1 < id;
		}

		// The command ID of the auxiliary, or no value if this is not one with a certain ID.
		std::optional<uint8_t> LightCommandId(const std::shared_ptr<Kernel::AuxillaryDevice>& light)
		{
			const auto aux = (nullptr != light) ? light->AuxillaryTraits.TryGet(Auxillaries::JandyAuxillaryId{}) : std::nullopt;
			if (!aux.has_value() || (Auxillaries::JandyAuxillaryIds::ExtraAux == aux.value()))
			{
				return std::nullopt;
			}
			return static_cast<uint8_t>(ID_BEFORE_AUX_1 + std::to_underlying(aux.value()));
		}

		// The message fills the contents with zeros to 17 bytes. A REV T panel refuses a shorter one.
		void SendLong(const std::string& contents)
		{
			Messages::IAQMessage_ControlDataResponse(contents).Signal_MessageToSend();
		}

		// The number of commands, then all their IDs, then all their values.
		std::string CommandMessage(std::string_view ids, std::string_view values)
		{
			std::string message;
			message += static_cast<char>(Messages::JandyMessageIds::IAQ_CommandReady);
			message += static_cast<char>(ids.size());
			message += ids;
			message += values;
			return message;
		}
	}
	// unnamed namespace

	IAQDirectDevice::IAQDirectDevice(const std::shared_ptr<JandyDeviceType>& device_id, Kernel::HubLocator& hub_locator, DirectPanelFeatures features) :
		JandyController(device_id, hub_locator),
		Capabilities::Restartable(TIMEOUT_DURATION),
		Capabilities::Emulated(true),
		m_EquipmentHub(hub_locator.Find<Kernel::EquipmentHub>().get()),
		m_Features(features)
	{
		m_SlotManager.RegisterSlot_FilterByDeviceId<Messages::JandyMessage_Probe>(std::bind_front(&IAQDirectDevice::Slot_Probe, this), DeviceId().Id());
		m_SlotManager.RegisterSlot_FilterByDeviceId<Messages::IAQMessage_DeviceId>(std::bind_front(&IAQDirectDevice::Slot_DeviceId, this), DeviceId().Id());
		m_SlotManager.RegisterSlot_FilterByDeviceId<Messages::IAQMessage_Heartbeat>(std::bind_front(&IAQDirectDevice::Slot_Heartbeat, this), DeviceId().Id());
		m_SlotManager.RegisterSlot_FilterByDeviceId<Messages::IAQMessage_CommandReady>(std::bind_front(&IAQDirectDevice::Slot_CommandReady, this), DeviceId().Id());
		m_SlotManager.RegisterSlot_FilterByDeviceId<Messages::JandyMessage_Unknown>(std::bind_front(&IAQDirectDevice::Slot_Unknown, this), DeviceId().Id());

		// The status and the notices of changes are the same for each iAqualink. The panel can send
		// them to a different one: a REV T panel sent the notices that the app asked for to a real one.
		for (uint8_t address = PAGE_HALVES_BEGIN; address < PAGE_HALVES_END; ++address)
		{
			const JandyDeviceId page_half{ address };
			m_SlotManager.RegisterSlot_FilterByDeviceId<Messages::IAQMessage_MainStatus>(std::bind_front(&IAQDirectDevice::Slot_MainStatus, this), page_half);
			m_SlotManager.RegisterSlot_FilterByDeviceId<Messages::IAQMessage_AuxStatus>(std::bind_front(&IAQDirectDevice::Slot_AuxStatus, this), page_half);
			m_SlotManager.RegisterSlot_FilterByDeviceId<Messages::JandyMessage_Unknown>(std::bind_front(&IAQDirectDevice::Slot_PageHalfUnknown, this), page_half);
		}
	}

	Capabilities::ActuationResult IAQDirectDevice::SetPoolSetpoint(uint8_t temperature)
	{
		// The panel does not examine that the first set point is higher than the second one. The pages do.
		if (const auto second = (nullptr != m_DataHub) ? m_DataHub->PoolTempSetpoint2() : std::nullopt; second.has_value() && (temperature <= Kernel::ToPanelDegrees(*m_DataHub, second.value())))
		{
			return Capabilities::ActuationResult::NotSupported;
		}
		return Queue(Setpoint{ .body = Kernel::BodyOfWaterIds::Pool, .temperature = temperature });
	}

	bool IAQDirectDevice::CanChangePanelSetPoint(Kernel::PanelSetPoint set_point) const
	{
		return (Kernel::PanelSetPoint::SecondPool == set_point)
			&& (nullptr != m_DataHub)
			&& (Kernel::PoolConfigurations::SingleBody == m_DataHub->PoolConfiguration)
			&& Jandy::Startup::IsFeatureOn(m_DataHub->PanelFeatures.set_point_editing, Jandy::Startup::PanelFeature::SetPointEditing, m_DataHub->EquipmentVersions.FirmwareRevision(), m_DataHub->HasRealIAqualink)
			&& !m_DataHub->IsReplay
			&& m_Features.setpoints && CanAcceptCommands();
	}

	Capabilities::ActuationResult IAQDirectDevice::ChangePanelSetPoint(Kernel::PanelSetPoint set_point, uint8_t degrees)
	{
		return CanChangePanelSetPoint(set_point)
			? Queue(Setpoint{ .body = Kernel::BodyOfWaterIds::Pool, .temperature = degrees, .is_second = true })
			: Capabilities::ActuationResult::NotSupported;
	}

	uint8_t IAQDirectDevice::SetpointCommandId(const Setpoint& setpoint) const
	{
		if ((nullptr != m_DataHub) && (Kernel::PoolConfigurations::SingleBody == m_DataHub->PoolConfiguration))
		{
			return setpoint.is_second ? ID_ONLY_SECOND_SETPOINT : ID_ONLY_FIRST_SETPOINT;
		}
		return (Kernel::BodyOfWaterIds::Spa == setpoint.body) ? ID_SPA_SETPOINT : ID_POOL_SETPOINT;
	}

	Capabilities::ActuationResult IAQDirectDevice::SetSpaSetpoint(uint8_t temperature)
	{
		if ((nullptr != m_DataHub) && (Kernel::PoolConfigurations::SingleBody == m_DataHub->PoolConfiguration))
		{
			return Capabilities::ActuationResult::MappingFailed;
		}
		return Queue(Setpoint{ .body = Kernel::BodyOfWaterIds::Spa, .temperature = temperature });
	}

	Capabilities::ActuationResult IAQDirectDevice::ActuateDevice(const std::shared_ptr<Kernel::AuxillaryDevice>& device, Capabilities::ActuationAction action)
	{
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("IAQDirectDevice::ActuateDevice", std::source_location::current());

		using namespace Kernel::AuxillaryTraitsTypes;

		if (nullptr == device)
		{
			return Capabilities::ActuationResult::MappingFailed;
		}

		std::optional<bool> on;
		if (Capabilities::ActuationAction::Toggle != action)
		{
			on = (Capabilities::ActuationAction::On == action);
		}
		else if (const auto before = ReportedOnState(*device); before.has_value())
		{
			on = !before.value();
		}
		if (!on.has_value())
		{
			return Capabilities::ActuationResult::MappingFailed;
		}

		if (const auto aux = device->AuxillaryTraits.TryGet(Auxillaries::JandyAuxillaryId{}); aux.has_value())
		{
			// The Extra Aux can be the solar heater, so its command is not certain.
			if (Auxillaries::JandyAuxillaryIds::ExtraAux == aux.value())
			{
				return Capabilities::ActuationResult::MappingFailed;
			}
			return Queue(Switch{ .id = static_cast<uint8_t>(ID_BEFORE_AUX_1 + std::to_underlying(aux.value())), .on = on.value() });
		}

		const auto label = device->AuxillaryTraits.TryGet(LabelTrait{}).value_or("");
		if ((device->AuxillaryTraits.TryGet(AuxillaryTypeTrait{}) == AuxillaryTypes::Pump) && label.contains("Filter"))
		{
			return Queue(Switch{ .id = ID_PUMP, .on = on.value() });
		}
		return Capabilities::ActuationResult::MappingFailed;
	}

	Capabilities::ActuationResult IAQDirectDevice::SetLightLevel(const std::shared_ptr<Kernel::AuxillaryDevice>& light, uint8_t percent)
	{
		constexpr uint8_t MAXIMUM_PERCENT{ 100 };
		if (MAXIMUM_PERCENT < percent)
		{
			return Capabilities::ActuationResult::InvalidValue;
		}
		const auto id = LightCommandId(light);
		return id.has_value() ? Queue(Light{ .id = id.value(), .kind = Messages::AuxSwitchKinds::Dimmer, .value = percent }) : Capabilities::ActuationResult::MappingFailed;
	}

	Capabilities::ActuationResult IAQDirectDevice::SetLightColour(const std::shared_ptr<Kernel::AuxillaryDevice>& light, uint8_t position)
	{
		const auto id = LightCommandId(light);
		return id.has_value() ? Queue(Light{ .id = id.value(), .kind = Messages::AuxSwitchKinds::ColourLight, .value = position }) : Capabilities::ActuationResult::MappingFailed;
	}

	Capabilities::ActuationResult IAQDirectDevice::SetHeaterMode(Kernel::BodyOfWaterIds heater_body, bool enable)
	{
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("IAQDirectDevice::SetHeaterMode", std::source_location::current());

		// The other panel types use these IDs for different heaters.
		if ((nullptr == m_DataHub) || (Kernel::PoolConfigurations::DualBody_SharedEquipment != m_DataHub->PoolConfiguration))
		{
			return Capabilities::ActuationResult::MappingFailed;
		}

		switch (heater_body)
		{
		case Kernel::BodyOfWaterIds::Pool:
			return Queue(Switch{ .id = ID_POOL_HEATER, .on = enable });
		case Kernel::BodyOfWaterIds::Spa:
			return Queue(Switch{ .id = ID_SPA_HEATER, .on = enable });
		case Kernel::BodyOfWaterIds::Shared:
			return Queue(Switch{ .id = ID_SOLAR_HEATER, .on = enable });
		default:
			return Capabilities::ActuationResult::MappingFailed;
		}
	}

	Capabilities::ActuationResult IAQDirectDevice::SetCirculationMode(Kernel::CirculationModes mode)
	{
		if ((Kernel::CirculationModes::Pool != mode) && (Kernel::CirculationModes::Spa != mode))
		{
			return Capabilities::ActuationResult::NotSupported;
		}
		if ((nullptr != m_DataHub) && m_DataHub->HasSeparateEquipment())
		{
			// This ID switches the spa pump there, and that is not a choice between the pool and the spa.
			return Capabilities::ActuationResult::MappingFailed;
		}
		return Queue(Switch{ .id = ID_SPA_MODE, .on = (Kernel::CirculationModes::Spa == mode) });
	}

	void IAQDirectDevice::LimitFeatures(DirectPanelFeatures features)
	{
		m_CancelNotices = m_AskedForNotices && m_Features.change_notices && !features.change_notices;
		m_Features = features;
	}

	bool IAQDirectDevice::CanAcceptCommands() const
	{
		return IsEmulationActive() && IsRunning() && !m_RefusedByPanel && (m_Heartbeats >= HEARTBEATS_BEFORE_COMMANDS);
	}

	Capabilities::ActuationResult IAQDirectDevice::Queue(const Setpoint& setpoint)
	{
		if (!m_Features.setpoints || !CanAcceptCommands())
		{
			return Capabilities::ActuationResult::NotSupported;
		}

		if (!m_Command.has_value())
		{
			m_Command = Command{ .setpoints = { setpoint } };
			return Capabilities::ActuationResult::Accepted;
		}

		// The other set point can go in the same message, if that is not sent yet.
		auto& command = m_Command.value();
		const bool is_unsent = (Stage::AskForTurn == command.stage) || (Stage::AwaitCommandReady == command.stage);
		if ((1 == command.setpoints.size()) && !setpoint.IsSameTarget(command.setpoints.front()) && is_unsent)
		{
			command.setpoints.push_back(setpoint);
			return Capabilities::ActuationResult::Accepted;
		}
		return Capabilities::ActuationResult::Busy;
	}

	Capabilities::ActuationResult IAQDirectDevice::Queue(const Switch& power)
	{
		// The value 0 switches a dimmer or a colour light off. To switch one on needs a level or a colour.
		if (const auto light = m_Lights.find(power.id); !power.on && (m_Lights.end() != light) && CanSetLights())
		{
			return Queue(Light{ .id = power.id, .kind = light->second.kind, .value = 0 });
		}

		if (!m_Features.switching || !CanAcceptCommands() || m_NotRelays.contains(power.id))
		{
			return Capabilities::ActuationResult::NotSupported;
		}

		if (m_Command.has_value())
		{
			return Capabilities::ActuationResult::Busy;
		}

		m_Command = Command{ .power = power, .stage = m_CommandsWork ? Stage::AskForState : Stage::AskForTurn };
		return Capabilities::ActuationResult::Accepted;
	}

	Capabilities::ActuationResult IAQDirectDevice::Queue(const Light& light)
	{
		if (!CanSetLights() || !CanAcceptCommands())
		{
			return Capabilities::ActuationResult::NotSupported;
		}
		if (m_Command.has_value())
		{
			return Capabilities::ActuationResult::Busy;
		}

		// The same command would change the state of a relay, so read the type first.
		m_Command = Command{ .light = light, .stage = Stage::AskForState };
		return Capabilities::ActuationResult::Accepted;
	}

	void IAQDirectDevice::Enter(Stage stage)
	{
		m_Command->stage = stage;
		m_Command->heartbeats = 0;
	}

	bool IAQDirectDevice::IsConfirmed() const
	{
		if (m_Command->power.has_value())
		{
			const auto state = m_States.find(m_Command->power->id);
			return (m_States.end() != state) && (state->second == m_Command->power->on);
		}
		if (const auto& light = m_Command->light; light.has_value())
		{
			const auto state = m_Lights.find(light->id);
			if ((m_Lights.end() == state) || (light->kind != state->second.kind))
			{
				return false;
			}
			// The panel does not report a colour, so there the state is all that it shows.
			return (Messages::AuxSwitchKinds::Dimmer == light->kind) ? (state->second.level == light->value) : (state->second.is_on == (0 != light->value));
		}
		return (nullptr != m_DataHub) && std::ranges::all_of(m_Command->setpoints, [this](const Setpoint& setpoint)
			{
				return setpoint.is_second
					? PanelSetPointReported(*m_DataHub, Kernel::PanelSetPoint::SecondPool, setpoint.temperature, m_Command->sent_at)
					: SetpointReported(*m_DataHub, setpoint.body, setpoint.temperature, m_Command->sent_at);
			});
	}

	bool IAQDirectDevice::IsHeldByHeaterCooldown() const
	{
		const auto& power = m_Command->power;
		if ((nullptr == m_DataHub) || !power.has_value() || power->on || ((ID_PUMP != power->id) && (ID_SPA_MODE != power->id)))
		{
			return false;
		}

		return m_DataHub->BeginHeaterCooldown((ID_PUMP == power->id) ? Kernel::DataHub::CooldownReason::FilterPumpOff : Kernel::DataHub::CooldownReason::SpaModeOff);
	}

	void IAQDirectDevice::Finish(std::string_view outcome)
	{
		LogInfo(Channel::Devices, std::format("IAQ ({}): One-message command complete: {}", DeviceId(), outcome));
		m_Command.reset();
	}

	void IAQDirectDevice::AnswerIdleHeartbeat()
	{
		if (!IsEmulationActive())
		{
			Signal_AckMessage(PRESENT, NOTHING);
		}
		else if (m_Features.change_notices && !m_NoticesRefused && !m_AskedForNotices && (m_Heartbeats >= HEARTBEATS_BEFORE_COMMANDS))
		{
			m_AskedForNotices = true;
			Signal_AckMessage(PRESENT, ASK_WHICH_CHANGES);
		}
		else if (std::exchange(m_CancelNotices, false))
		{
			// The answer to the question that follows has no devices.
			Signal_AckMessage(PRESENT, ASK_WHICH_CHANGES);
		}
		else if (std::exchange(m_WantMainStatus, false))
		{
			Signal_AckMessage(PRESENT, SEND_MAIN_STATUS);
		}
		else if (std::exchange(m_WantAuxStatus, false))
		{
			Signal_AckMessage(PRESENT, SEND_AUX_STATUS);
		}
		else
		{
			Signal_AckMessage(PRESENT, NOTHING);
		}
	}

	void IAQDirectDevice::AnswerWhichChanges()
	{
		if (++m_ChangesQuestions > ANSWERS_TO_ONE_QUESTION)
		{
			if (!std::exchange(m_NoticesRefused, true))
			{
				LogWarning(Channel::Devices, std::format("IAQ ({}): The panel did not take the answer about the changes to report. The app does not ask for change notices again until contact starts again after a stop", DeviceId()));
			}
			Signal_AckMessage(QUERY_CHANGES, NOTHING);
			return;
		}

		std::string answer(1, static_cast<char>(QUERY_CHANGES));
		if (m_Features.change_notices)
		{
			answer.append(ALL_DEVICES.begin(), ALL_DEVICES.end());
		}
		SendLong(answer);
	}

	void IAQDirectDevice::AnswerHeartbeat()
	{
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("IAQDirectDevice::AnswerHeartbeat", std::source_location::current());

		if (IsReplyHeld())
		{
			return;
		}

		if (!m_Command.has_value())
		{
			AnswerIdleHeartbeat();
			return;
		}

		auto& command = m_Command.value();
		if ((Stage::AwaitProof == command.stage) && command.is_status_seen)
		{
			// The panel sent the status, and continued without asking for the command again.
			m_CommandsWork = true;
			Enter(Stage::AskForState);
		}

		const uint8_t send_status = (command.light.has_value() || (command.power.has_value() && IsAuxiliary(command.power->id))) ? SEND_AUX_STATUS : SEND_MAIN_STATUS;
		const auto waited_for = [&command](uint32_t heartbeats) { return ++command.heartbeats >= heartbeats; };

		switch (command.stage)
		{
		case Stage::AskForState:
			m_States.clear();
			m_Lights.clear();
			Signal_AckMessage(PRESENT, send_status);
			Enter(Stage::AwaitState);
			break;

		case Stage::AwaitState:
			Signal_AckMessage(PRESENT, NOTHING);
			if (waited_for(HEARTBEATS_TO_CONFIRM))
			{
				HandOver("it did not report the state of the equipment");
			}
			break;

		case Stage::AskForTurn:
			Signal_AckMessage(PRESENT_WITH_COMMAND, GIVE_ME_A_TURN);
			Enter(Stage::AwaitCommandReady);
			break;

		case Stage::AwaitCommandReady:
			Signal_AckMessage(PRESENT, NOTHING);
			if (waited_for(HEARTBEATS_TO_GET_A_TURN))
			{
				HandOver("it gave no turn to send the command");
			}
			break;

		case Stage::AwaitProof:
			Signal_AckMessage(PRESENT, NOTHING);
			if (waited_for(HEARTBEATS_TO_CONFIRM))
			{
				HandOver("it did not answer a refresh");
			}
			break;

		case Stage::AskForReport:
			Signal_AckMessage(PRESENT, send_status);
			Enter(Stage::AwaitReport);
			break;

		case Stage::AwaitReport:
			// A colour light is off for a part of the time that the panel needs.
			Signal_AckMessage(PRESENT, command.light.has_value() ? send_status : NOTHING);
			if (IsConfirmed())
			{
				m_CommandsWork = true;
				const auto sent_ids = m_Command->sent_ids;
				Finish("the panel reports the change");
				std::ranges::for_each(sent_ids, [this](const auto& command_id) { ReportCommandApplied(command_id); });
			}
			else if (waited_for(command.light.has_value() ? HEARTBEATS_TO_CONFIRM_COLOUR : HEARTBEATS_TO_CONFIRM))
			{
				if (command.light.has_value())
				{
					// The command sets a value, so the panel can still do it. The other commands continue.
					Finish("the panel did not report the value that the app sent");
				}
				else if (IsHeldByHeaterCooldown())
				{
					Finish("the panel keeps the water moving after heating");
				}
				else
				{
					HandOver("it did not report the change");
				}
			}
			break;
		}
	}

	void IAQDirectDevice::OnStates(bool is_auxiliaries)
	{
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("IAQDirectDevice::OnStates", std::source_location::current());

		if (!m_Command.has_value())
		{
			return;
		}

		if (const auto& light = m_Command->light; light.has_value())
		{
			if ((Stage::AwaitState != m_Command->stage) || !is_auxiliaries)
			{
				return;
			}

			const auto state = m_Lights.find(light->id);
			if ((m_Lights.end() == state) || (light->kind != state->second.kind))
			{
				m_Command.reset();
				ReportCommandAbandoned("the panel does not report this equipment as that type of light");
			}
			else if (IsConfirmed() && ((Messages::AuxSwitchKinds::Dimmer == light->kind) || (0 == light->value)))
			{
				ReportCommandSent();
				Finish("the light already had that value, so the app sent nothing");
			}
			else
			{
				Enter(Stage::AskForTurn);
			}
			return;
		}

		if (!m_Command->power.has_value())
		{
			return;
		}

		if ((Stage::AwaitProof == m_Command->stage) && !is_auxiliaries)
		{
			m_Command->is_status_seen = true;
		}
		else if ((Stage::AwaitState == m_Command->stage) && (is_auxiliaries == IsAuxiliary(m_Command->power->id)))
		{
			if (!m_States.contains(m_Command->power->id))
			{
				// For a dimmer or a colour light, the command also sets the level or the colour.
				m_Command.reset();
				ReportCommandAbandoned("the panel does not report this equipment as an on/off switch");
			}
			else if (IsConfirmed())
			{
				ReportCommandSent();
				Finish("the equipment was already in that state, so the app sent nothing");
			}
			else
			{
				Enter(Stage::AskForTurn);
			}
		}
	}

	void IAQDirectDevice::HandOver(std::string_view reason)
	{
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("IAQDirectDevice::HandOver", std::source_location::current());

		m_RefusedByPanel = true;
		LogWarning(Channel::Devices, std::format("IAQ ({}): The panel did not do a one-message command: {}. The app uses a different route from now on", DeviceId(), reason));

		const auto command = std::exchange(m_Command, std::nullopt).value();
		if (command.power.has_value() || command.light.has_value())
		{
			ReportCommandAbandoned("the panel did not do the one-message command");
		}
		for (const auto& setpoint : command.setpoints)
		{
			if (GiveToNextController(setpoint))
			{
				ReportCommandSent();
			}
			else
			{
				ReportCommandAbandoned("the panel did not do the one-message command, and no other controller could do it");
			}
		}
	}

	bool IAQDirectDevice::GiveToNextController(const Setpoint& setpoint)
	{
		if (setpoint.is_second)
		{
			return GiveToNext<Capabilities::PanelSetPointEditor>(CommandKind::ChangeSecondSetPoint, [&setpoint](Capabilities::PanelSetPointEditor& controller)
				{
					return controller.ChangePanelSetPoint(Kernel::PanelSetPoint::SecondPool, setpoint.temperature);
				});
		}
		return GiveToNext<Capabilities::SetpointController>(CommandKind::SetTemperature, [&setpoint](Capabilities::SetpointController& controller)
			{
				return (Kernel::BodyOfWaterIds::Spa == setpoint.body) ? controller.SetSpaSetpoint(setpoint.temperature) : controller.SetPoolSetpoint(setpoint.temperature);
			});
	}

	template<typename Controller, typename Action>
	bool IAQDirectDevice::GiveToNext(CommandKind command, const Action& action)
	{
		const std::string panel_revision{ (nullptr != m_DataHub) ? m_DataHub->EquipmentVersions.FirmwareRevision() : std::string{} };

		std::vector<std::pair<RouteRank, Controller*>> controllers;
		m_EquipmentHub->ForEachDevice([&](Interfaces::IDevice& device)
			{
				auto* controller = dynamic_cast<Controller*>(&device);
				if ((nullptr == controller) || (this == controller))
				{
					return;
				}
				if (const auto rank = RankOf(command, device, controller->ControllerPriority(), panel_revision); rank.has_value())
				{
					controllers.emplace_back(rank.value(), controller);
				}
			});
		std::ranges::stable_sort(controllers, {}, &std::pair<RouteRank, Controller*>::first);

		return std::ranges::any_of(controllers, [&action](const auto& candidate) { return Capabilities::ActuationResult::Accepted == action(*candidate.second); });
	}

	void IAQDirectDevice::WatchdogTimeoutOccurred()
	{
		m_Heartbeats = 0;
		m_AskedForNotices = false;
		m_ChangesQuestions = 0;
		m_NoticesRefused = false;
		DropPendingWork("the panel stopped contact with the controller");
	}

	void IAQDirectDevice::DropPendingWork(std::string_view reason)
	{
		m_Command.reset();
		ReportAllCommandsAbandoned(std::string{ reason });
	}

	void IAQDirectDevice::Slot_Probe(const Messages::JandyMessage_Probe&)
	{
		// The panel starts contact again, and does not keep the list of changes to report.
		m_Heartbeats = 0;
		m_AskedForNotices = false;
		m_ChangesQuestions = 0;

		Signal_AckMessage(NOTHING, NOTHING);
		Restartable::Kick();
	}

	void IAQDirectDevice::Slot_DeviceId(const Messages::IAQMessage_DeviceId& msg)
	{
		Signal_AckMessage(msg.RawId(), NOTHING);
		Restartable::Kick();
	}

	void IAQDirectDevice::Slot_Heartbeat(const Messages::IAQMessage_Heartbeat&)
	{
		m_ChangesQuestions = 0;
		AnswerHeartbeat();
		++m_Heartbeats;
		Restartable::Kick();
	}

	void IAQDirectDevice::Slot_CommandReady(const Messages::IAQMessage_CommandReady& msg)
	{
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("IAQDirectDevice::Slot_CommandReady", std::source_location::current());

		if (IsReplyHeld())
		{
			Restartable::Kick();
			return;
		}

		if (IsEmulationActive() && m_Command.has_value() && (Stage::AwaitProof == m_Command->stage))
		{
			// A status alone is no proof, because the panel also sends one for other reasons.
			Signal_AckMessage(msg.RawId(), NOTHING);
			HandOver("it did not take a refresh");
		}
		else if (!IsEmulationActive() || !m_Command.has_value() || (Stage::AwaitCommandReady != m_Command->stage))
		{
			Signal_AckMessage(msg.RawId(), NOTHING);
		}
		else if (m_Command->power.has_value() && !m_CommandsWork)
		{
			LogInfo(Channel::Devices, std::format("IAQ ({}): Sending a refresh, to see if the panel does one-message commands", DeviceId()));
			SendLong(CommandMessage(std::string(1, static_cast<char>(ID_REFRESH)), std::string(1, '\0')));
			Enter(Stage::AwaitProof);
		}
		else if (m_Command->power.has_value() && IsConfirmed())
		{
			// It changed after the device read the state. The command would change it back.
			Signal_AckMessage(msg.RawId(), NOTHING);
			ReportCommandSent();
			Finish("the equipment is now in that state, so the app sent nothing");
		}
		else
		{
			std::string ids;
			std::string values;
			if (const auto& power = m_Command->power; power.has_value())
			{
				LogInfo(Channel::Devices, std::format("IAQ ({}): Switching item 0x{:02x} {} in one message", DeviceId(), power->id, power->on ? "on" : "off"));
				ids += static_cast<char>(power->id);
				values += '\0';
				m_Command->sent_ids.push_back(ReportCommandSent());
			}
			if (const auto& light = m_Command->light; light.has_value())
			{
				LogInfo(Channel::Devices, std::format("IAQ ({}): Setting light 0x{:02x} to {} in one message", DeviceId(), light->id, light->value));
				ids += static_cast<char>(light->id);
				values += static_cast<char>(light->value);
				m_Command->sent_ids.push_back(ReportCommandSent());
			}
			for (const auto& setpoint : m_Command->setpoints)
			{
				LogInfo(Channel::Devices, std::format("IAQ ({}): Sending the {} set point {} in one message", DeviceId(), magic_enum::enum_name(setpoint.body), setpoint.temperature));
				ids += static_cast<char>(SetpointCommandId(setpoint));
				values += '\0';
				values += static_cast<char>(setpoint.temperature);
				m_Command->sent_ids.push_back(ReportCommandSent());
			}

			m_States.clear();
			m_Lights.clear();
			m_Command->sent_at = std::chrono::system_clock::now();
			SendLong(CommandMessage(ids, values));
			Enter(Stage::AskForReport);
		}
		Restartable::Kick();
	}

	void IAQDirectDevice::Slot_Unknown(const Messages::JandyMessage_Unknown& msg)
	{
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("IAQDirectDevice::Slot_Unknown", std::source_location::current());

		if (IsReplyHeld())
		{
			Restartable::Kick();
			return;
		}

		switch (const auto id = msg.RawId(); id)
		{
		case INIT_NAME:
		case INIT_FLAG_52:
		case INIT_FLAG_59:
		case INIT_CONFIG:
			Signal_AckMessage(id, NOTHING);
			break;

		case QUERY_FIRMWARE:
			if (IsEmulationActive())
			{
				SendLong(std::string(1, static_cast<char>(id)));
			}
			break;

		case QUERY_CHANGES:
			if (IsEmulationActive())
			{
				AnswerWhichChanges();
			}
			break;

		default:
			LogDebug(Channel::Devices, [&] { return std::format("IAQ ({}): No answer is known for message 0x{:02x}", DeviceId(), id); });
			break;
		}
		Restartable::Kick();
	}

	void IAQDirectDevice::Slot_MainStatus(const Messages::IAQMessage_MainStatus& msg)
	{
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("IAQDirectDevice::Slot_MainStatus", std::source_location::current());

		const auto& reported = msg.DeviceIds();
		if (std::ranges::contains(reported, ID_PUMP))
		{
			m_States[ID_PUMP] = msg.PumpOn();
		}
		if (std::ranges::contains(reported, ID_SPA_MODE))
		{
			m_States[ID_SPA_MODE] = msg.SpaMode();
		}

		const auto store_heater = [this](uint8_t id, Kernel::HeaterStatuses status)
		{
			if (Kernel::HeaterStatuses::Unknown != status)
			{
				m_States[id] = (Kernel::HeaterStatuses::Off != status);
			}
		};
		store_heater(ID_POOL_HEATER, msg.PoolHeaterStatus());
		store_heater(ID_SPA_HEATER, msg.SpaHeaterStatus());
		store_heater(ID_SOLAR_HEATER, msg.SolarHeaterStatus());

		OnStates(false);
	}

	void IAQDirectDevice::Slot_AuxStatus(const Messages::IAQMessage_AuxStatus& msg)
	{
		for (const auto& aux : msg.Devices())
		{
			const auto id = static_cast<uint8_t>(ID_BEFORE_AUX_1 + aux.device_index);
			if (Messages::AuxSwitchKinds::Relay == aux.kind)
			{
				m_States[id] = aux.is_on;
				m_NotRelays.erase(id);
			}
			else
			{
				m_NotRelays.insert(id);
				m_Lights[id] = LightState{ .kind = aux.kind, .level = aux.is_on ? aux.value : uint8_t{ 0 }, .is_on = aux.is_on };
			}
		}

		OnStates(true);
	}

	void IAQDirectDevice::Slot_PageHalfUnknown(const Messages::JandyMessage_Unknown& msg)
	{
		if (REPORT != msg.RawId())
		{
			return;
		}

		// The page half does not know this message, and the panel sends it again without an answer.
		// Each other iAqualink answers for itself.
		if ((DeviceId().Id()() - HALF_OFFSET) == msg.Destination().Id()())
		{
			Signal_AckMessage(REPORT, NOTHING);
		}

		if (!msg.Payload().empty() && (REPORT_OF_CHANGES == msg.Payload().front()))
		{
			// The status messages are already decoded, so read them and not the list of changes.
			m_WantMainStatus = true;
			m_WantAuxStatus = true;
		}
	}

	nlohmann::json IAQDirectDevice::DescribeDiagnostics() const
	{
		nlohmann::json j;

		j["device_type"] = "IAQDirect";
		j["device_id"] = std::format("0x{:02x}", DeviceId().Id()());
		j["is_emulated"] = IsEmulated();
		j["emulation_suppressed"] = IsEmulationSuppressed();
		j["is_running"] = IsRunning();
		j["heartbeats"] = m_Heartbeats;
		j["refused_by_panel"] = m_RefusedByPanel;
		j["setpoints"] = m_Features.setpoints;
		j["switching"] = m_Features.switching;
		j["change_notices"] = m_Features.change_notices;
		j["lights"] = m_Features.lights;

		return j;
	}

}
// namespace AqualinkAutomate::Devices
