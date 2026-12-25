#include <algorithm>
#include <format>
#include <functional>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include <magic_enum/magic_enum.hpp>

#include "devices/command_routes.h"
#include "devices/iaq_direct_device.h"
#include "devices/setpoint_evidence.h"
#include "formatters/jandy_device_formatters.h"
#include "kernel/data_hub.h"
#include "logging/logging.h"
#include "messages/iaq/iaq_message_control_data_response.h"
#include "messages/jandy_message_ids.h"

using namespace AqualinkAutomate::Logging;

namespace AqualinkAutomate::Devices
{

	namespace
	{
		// Heartbeat replies. A real module on a REV T panel sends the first two. AqualinkD sends the
		// third, which does not occur in our recordings.
		constexpr uint8_t PRESENT{ 0x1F };
		constexpr uint8_t SEND_MAIN_STATUS{ 0x08 };
		constexpr uint8_t PRESENT_WITH_COMMAND{ 0x3F };
		constexpr uint8_t GIVE_ME_A_TURN{ 0x20 };

		constexpr uint8_t NOTHING{ 0x00 };

		// Messages to 0xA0-0xA3 that the app does not decode. A real module acknowledges the first
		// group with their own command byte, and answers the second group with a long message.
		constexpr uint8_t INIT_NAME{ 0x50 };
		constexpr uint8_t INIT_FLAG_52{ 0x52 };
		constexpr uint8_t INIT_FLAG_59{ 0x59 };
		constexpr uint8_t INIT_CONFIG{ 0x61 };
		constexpr uint8_t QUERY_FIRMWARE{ 0x55 };
		constexpr uint8_t QUERY_58{ 0x58 };

		// The fields of a set point command. The numbers are also the field IDs of MainStatus.
		constexpr uint8_t FIELD_POOL_SETPOINT{ 0x05 };
		constexpr uint8_t FIELD_SPA_SETPOINT{ 0x06 };

		void SendLong(const std::string& contents)
		{
			Messages::IAQMessage_ControlDataResponse(contents).Signal_MessageToSend();
		}

		std::string SetpointMessage(Kernel::BodyOfWaterIds body, uint8_t temperature)
		{
			const uint8_t field = (Kernel::BodyOfWaterIds::Spa == body) ? FIELD_SPA_SETPOINT : FIELD_POOL_SETPOINT;
			return
			{
				static_cast<char>(Messages::JandyMessageIds::IAQ_CommandReady), '\x01',
				static_cast<char>(field), '\x00', static_cast<char>(temperature)
			};
		}
	}
	// unnamed namespace

	IAQDirectDevice::IAQDirectDevice(const std::shared_ptr<JandyDeviceType>& device_id, Kernel::HubLocator& hub_locator) :
		JandyController(device_id, hub_locator),
		Capabilities::Restartable(TIMEOUT_DURATION),
		Capabilities::Emulated(true),
		m_EquipmentHub(hub_locator.Find<Kernel::EquipmentHub>().get())
	{
		m_SlotManager.RegisterSlot_FilterByDeviceId<Messages::JandyMessage_Probe>(std::bind_front(&IAQDirectDevice::Slot_Probe, this), DeviceId().Id());
		m_SlotManager.RegisterSlot_FilterByDeviceId<Messages::IAQMessage_DeviceId>(std::bind_front(&IAQDirectDevice::Slot_DeviceId, this), DeviceId().Id());
		m_SlotManager.RegisterSlot_FilterByDeviceId<Messages::IAQMessage_Heartbeat>(std::bind_front(&IAQDirectDevice::Slot_Heartbeat, this), DeviceId().Id());
		m_SlotManager.RegisterSlot_FilterByDeviceId<Messages::IAQMessage_CommandReady>(std::bind_front(&IAQDirectDevice::Slot_CommandReady, this), DeviceId().Id());
		m_SlotManager.RegisterSlot_FilterByDeviceId<Messages::JandyMessage_Unknown>(std::bind_front(&IAQDirectDevice::Slot_Unknown, this), DeviceId().Id());
	}

	Capabilities::ActuationResult IAQDirectDevice::SetPoolSetpoint(uint8_t temperature)
	{
		return Queue(Kernel::BodyOfWaterIds::Pool, temperature);
	}

	Capabilities::ActuationResult IAQDirectDevice::SetSpaSetpoint(uint8_t temperature)
	{
		return Queue(Kernel::BodyOfWaterIds::Spa, temperature);
	}

	Capabilities::ActuationResult IAQDirectDevice::Queue(Kernel::BodyOfWaterIds body, uint8_t temperature)
	{
		if (!IsEmulationActive() || !IsRunning() || m_RefusedByPanel || (m_Heartbeats < HEARTBEATS_BEFORE_COMMANDS))
		{
			return Capabilities::ActuationResult::NotSupported;
		}

		if (m_Command.has_value())
		{
			return Capabilities::ActuationResult::Busy;
		}

		m_Command = SetpointCommand{ .body = body, .temperature = temperature };
		return Capabilities::ActuationResult::Accepted;
	}

	void IAQDirectDevice::AnswerHeartbeat()
	{
		if (!m_Command.has_value())
		{
			Signal_AckMessage(PRESENT, NOTHING);
			return;
		}

		auto& command = m_Command.value();
		switch (command.stage)
		{
		case Stage::AskForTurn:
			Signal_AckMessage(PRESENT_WITH_COMMAND, GIVE_ME_A_TURN);
			command.stage = Stage::AwaitCommandReady;
			break;

		case Stage::AwaitCommandReady:
			Signal_AckMessage(PRESENT, NOTHING);
			if (++command.heartbeats >= HEARTBEATS_TO_GET_A_TURN)
			{
				HandOver("it gave no turn to send the command");
			}
			break;

		case Stage::AskForStatus:
			Signal_AckMessage(PRESENT, SEND_MAIN_STATUS);
			command.stage = Stage::AwaitReport;
			command.heartbeats = 0;
			break;

		case Stage::AwaitReport:
			Signal_AckMessage(PRESENT, NOTHING);
			if ((nullptr != m_DataHub) && SetpointReported(*m_DataHub, command.body, command.temperature, command.sent_at))
			{
				LogInfo(Channel::Devices, std::format("IAQ ({}): The panel reports the {} set point {}", DeviceId(), magic_enum::enum_name(command.body), command.temperature));
				m_Command.reset();
			}
			else if (++command.heartbeats >= HEARTBEATS_TO_CONFIRM)
			{
				HandOver("it did not report the new set point");
			}
			break;
		}
	}

	void IAQDirectDevice::HandOver(std::string_view reason)
	{
		m_RefusedByPanel = true;
		LogWarning(Channel::Devices, std::format("IAQ ({}): The panel did not do a one-message command: {}. The app uses a different route from now on", DeviceId(), reason));

		const auto command = std::exchange(m_Command, std::nullopt);
		if (command.has_value() && GiveToNextController(command.value()))
		{
			ReportCommandSent();
		}
		else
		{
			ReportCommandAbandoned("the panel did not do the one-message command, and no other controller could do it");
		}
	}

	bool IAQDirectDevice::GiveToNextController(const SetpointCommand& command)
	{
		const std::string panel_revision{ (nullptr != m_DataHub) ? m_DataHub->EquipmentVersions.FirmwareRevision() : std::string{} };

		std::vector<std::pair<RouteRank, Capabilities::SetpointController*>> controllers;
		m_EquipmentHub->ForEachDevice([&](Interfaces::IDevice& device)
			{
				auto* controller = dynamic_cast<Capabilities::SetpointController*>(&device);
				if ((nullptr == controller) || (this == controller))
				{
					return;
				}
				if (const auto rank = RankOf(CommandKind::SetTemperature, device, controller->ControllerPriority(), panel_revision); rank.has_value())
				{
					controllers.emplace_back(rank.value(), controller);
				}
			});
		std::ranges::stable_sort(controllers, {}, &std::pair<RouteRank, Capabilities::SetpointController*>::first);

		return std::ranges::any_of(controllers, [&command](const auto& candidate)
			{
				const auto result = (Kernel::BodyOfWaterIds::Spa == command.body)
					? candidate.second->SetSpaSetpoint(command.temperature)
					: candidate.second->SetPoolSetpoint(command.temperature);
				return Capabilities::ActuationResult::Accepted == result;
			});
	}

	void IAQDirectDevice::WatchdogTimeoutOccurred()
	{
		m_Heartbeats = 0;
		DropPendingWork("the panel stopped contact with the controller");
	}

	void IAQDirectDevice::DropPendingWork(std::string_view reason)
	{
		m_Command.reset();
		ReportAllCommandsAbandoned(std::string{ reason });
	}

	void IAQDirectDevice::Slot_Probe(const Messages::JandyMessage_Probe&)
	{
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
		AnswerHeartbeat();
		++m_Heartbeats;
		Restartable::Kick();
	}

	void IAQDirectDevice::Slot_CommandReady(const Messages::IAQMessage_CommandReady& msg)
	{
		if (IsEmulationActive() && m_Command.has_value() && (Stage::AwaitCommandReady == m_Command->stage))
		{
			LogInfo(Channel::Devices, std::format("IAQ ({}): Sending the {} set point {} in one message", DeviceId(), magic_enum::enum_name(m_Command->body), m_Command->temperature));
			m_Command->sent_at = std::chrono::system_clock::now();
			m_Command->stage = Stage::AskForStatus;
			SendLong(SetpointMessage(m_Command->body, m_Command->temperature));
			ReportCommandSent();
		}
		else
		{
			Signal_AckMessage(msg.RawId(), NOTHING);
		}
		Restartable::Kick();
	}

	void IAQDirectDevice::Slot_Unknown(const Messages::JandyMessage_Unknown& msg)
	{
		switch (const auto id = msg.RawId(); id)
		{
		case INIT_NAME:
		case INIT_FLAG_52:
		case INIT_FLAG_59:
		case INIT_CONFIG:
			Signal_AckMessage(id, NOTHING);
			break;

		case QUERY_FIRMWARE:
		case QUERY_58:
			if (IsEmulationActive())
			{
				SendLong(std::string(1, static_cast<char>(id)));
			}
			break;

		default:
			LogDebug(Channel::Devices, std::format("IAQ ({}): No answer is known for message 0x{:02x}", DeviceId(), id));
			break;
		}
		Restartable::Kick();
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

		return j;
	}

}
// namespace AqualinkAutomate::Devices
