#pragma once

#include <chrono>
#include <cstdint>
#include <memory>
#include <optional>
#include <string_view>

#include <nlohmann/json.hpp>

#include "devices/capabilities/command_history.h"
#include "devices/capabilities/describable.h"
#include "devices/capabilities/emulated.h"
#include "devices/capabilities/restartable.h"
#include "devices/capabilities/setpoint_controller.h"
#include "devices/jandy_controller.h"
#include "devices/jandy_device_types.h"
#include "kernel/body_of_water_ids.h"
#include "kernel/equipment_hub.h"
#include "kernel/hub_locator.h"
#include "messages/iaq/iaq_message_command_ready.h"
#include "messages/iaq/iaq_message_device_id.h"
#include "messages/iaq/iaq_message_heartbeat.h"
#include "messages/jandy_message_probe.h"
#include "messages/jandy_message_unknown.h"

namespace AqualinkAutomate::Devices
{

	// The 0xA0-0xA3 half of an emulated iAqualink. The controller contacts it when it has a page
	// panel at the matching 0x30-0x33 address. Its commands need no pages: the device asks for a turn
	// in a heartbeat reply, the controller sends CommandReady, and the reply to that is the complete
	// command. See "One-message commands" in docs/iaqualink2_init_handshake.md.
	//
	// It sends only temperature set points at this time. If the panel does not report the new set
	// point, the device gives the command to the next controller, and accepts no more commands.
	class IAQDirectDevice : public JandyController, public Capabilities::Restartable, public Capabilities::Emulated, public Capabilities::Describable, public Capabilities::SetpointController, public Capabilities::CommandHistory
	{
		inline static const std::chrono::seconds TIMEOUT_DURATION{ 30 };

		// The controller sends approximately one heartbeat each second.
		static constexpr uint32_t HEARTBEATS_BEFORE_COMMANDS{ 3 };
		static constexpr uint32_t HEARTBEATS_TO_GET_A_TURN{ 3 };
		static constexpr uint32_t HEARTBEATS_TO_CONFIRM{ 8 };

	public:
		IAQDirectDevice(const std::shared_ptr<JandyDeviceType>& device_id, Kernel::HubLocator& hub_locator);
		~IAQDirectDevice() override = default;

		Capabilities::ActuationResult SetPoolSetpoint(uint8_t temperature) override;
		Capabilities::ActuationResult SetSpaSetpoint(uint8_t temperature) override;
		Capabilities::ActuationPriority ControllerPriority() const override { return Capabilities::ActuationPriority::High; }

		// True when the panel did not do a command that the device sent.
		bool IsRefusedByPanel() const { return m_RefusedByPanel; }

		nlohmann::json DescribeDiagnostics() const override;

	private:
		enum class Stage
		{
			AskForTurn,        // the next heartbeat reply asks for a turn
			AwaitCommandReady,
			AskForStatus,      // the command is sent; the next heartbeat reply asks for the status
			AwaitReport
		};

		struct SetpointCommand
		{
			Kernel::BodyOfWaterIds body{ Kernel::BodyOfWaterIds::Pool };
			uint8_t temperature{ 0 };
			Stage stage{ Stage::AskForTurn };
			uint32_t heartbeats{ 0 };
			std::chrono::system_clock::time_point sent_at{};
		};

		Capabilities::ActuationResult Queue(Kernel::BodyOfWaterIds body, uint8_t temperature);

		// The panel did not do the command: let the next controller do it.
		void HandOver(std::string_view reason);
		bool GiveToNextController(const SetpointCommand& command);

		// Answer a heartbeat, and move the command on by one stage.
		void AnswerHeartbeat();

		void ProcessControllerUpdates() override {}
		void WatchdogTimeoutOccurred() override;
		void DropPendingWork(std::string_view reason) override;

		void Slot_Probe(const Messages::JandyMessage_Probe& msg);
		void Slot_DeviceId(const Messages::IAQMessage_DeviceId& msg);
		void Slot_Heartbeat(const Messages::IAQMessage_Heartbeat& msg);
		void Slot_CommandReady(const Messages::IAQMessage_CommandReady& msg);
		void Slot_Unknown(const Messages::JandyMessage_Unknown& msg);

		// Not a shared_ptr: the EquipmentHub owns this device.
		Kernel::EquipmentHub* m_EquipmentHub{ nullptr };
		std::optional<SetpointCommand> m_Command{};
		uint32_t m_Heartbeats{ 0 };
		bool m_RefusedByPanel{ false };
	};

}
// namespace AqualinkAutomate::Devices
