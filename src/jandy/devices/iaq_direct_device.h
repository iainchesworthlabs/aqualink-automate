#pragma once

#include <chrono>
#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <vector>

#include <nlohmann/json.hpp>

#include "devices/capabilities/circulation_controller.h"
#include "devices/capabilities/command_history.h"
#include "devices/capabilities/describable.h"
#include "devices/capabilities/device_actuator.h"
#include "devices/capabilities/emulated.h"
#include "devices/capabilities/heater_controller.h"
#include "devices/capabilities/light_controller.h"
#include "devices/capabilities/restartable.h"
#include "devices/capabilities/panel_set_point_editor.h"
#include "devices/capabilities/setpoint_controller.h"
#include "devices/command_routes.h"
#include "devices/jandy_controller.h"
#include "devices/jandy_device_types.h"
#include "kernel/body_of_water_ids.h"
#include "kernel/equipment_hub.h"
#include "kernel/hub_locator.h"
#include "messages/iaq/iaq_message_aux_status.h"
#include "messages/iaq/iaq_message_command_ready.h"
#include "messages/iaq/iaq_message_device_id.h"
#include "messages/iaq/iaq_message_heartbeat.h"
#include "messages/iaq/iaq_message_main_status.h"
#include "messages/jandy_message_probe.h"
#include "messages/jandy_message_unknown.h"

namespace AqualinkAutomate::Devices
{

	// What the direct panel may do. Each one is a separate setting.
	struct DirectPanelFeatures
	{
		bool setpoints{ true };
		bool switching{ false };        // on/off commands
		bool change_notices{ false };   // ask the panel to report each change of the equipment
		bool lights{ false };           // the level of a dimmer and the colour of a colour light

		bool IsAnyOn() const { return setpoints || switching || change_notices || lights; }
	};

	// The 0xA0-0xA3 half of an emulated iAqualink. The controller contacts it when it has a page
	// panel at the matching 0x30-0x33 address. Its commands need no pages: the device asks for a turn
	// in a heartbeat reply, the controller sends CommandReady, and the reply to that is the complete
	// command. See "One-message commands" in docs/iaqualink2_init_handshake.md.
	//
	// The on/off commands are toggles, so a repeated or late one switches the wrong way. The device
	// thus reads the state immediately before each one, sends it only if the state must change, and
	// never sends it again. Before the first one, it sends a refresh, which switches nothing, to
	// show that the panel does these commands.
	//
	// The command for a dimmer or a colour light has the same ID as the on/off command of a relay, but
	// it sets a value. The device sends it only after the panel reported that type of light.
	//
	// If the panel does not do a command, the device accepts no more. It gives a set point to the
	// next controller, but not an on/off command, because that one can still take effect.
	class IAQDirectDevice : public JandyController, public Capabilities::Restartable, public Capabilities::Emulated, public Capabilities::Describable, public Capabilities::SetpointController, public Capabilities::PanelSetPointEditor, public Capabilities::DeviceActuator, public Capabilities::HeaterController, public Capabilities::CirculationController, public Capabilities::LightController, public Capabilities::CommandHistory
	{
		inline static const std::chrono::seconds TIMEOUT_DURATION{ 30 };

		// The controller sends approximately one heartbeat each second.
		static constexpr uint32_t HEARTBEATS_BEFORE_COMMANDS{ 3 };
		static constexpr uint32_t HEARTBEATS_TO_GET_A_TURN{ 3 };
		static constexpr uint32_t HEARTBEATS_TO_CONFIRM{ 8 };

		// A colour light goes off and on for approximately 10 seconds before it has the new colour.
		static constexpr uint32_t HEARTBEATS_TO_CONFIRM_COLOUR{ 24 };

		// The panel asks the same question again if it does not take the answer, and stops contact
		// after ten times.
		static constexpr uint32_t ANSWERS_TO_ONE_QUESTION{ 4 };

	public:
		IAQDirectDevice(const std::shared_ptr<JandyDeviceType>& device_id, Kernel::HubLocator& hub_locator, DirectPanelFeatures features = {});
		~IAQDirectDevice() override = default;

		Capabilities::ActuationResult SetPoolSetpoint(uint8_t temperature) override;
		Capabilities::ActuationResult SetSpaSetpoint(uint8_t temperature) override;
		bool CanChangePanelSetPoint(Kernel::PanelSetPoint set_point) const override;
		Capabilities::ActuationResult ChangePanelSetPoint(Kernel::PanelSetPoint set_point, uint8_t degrees) override;
		Capabilities::ActuationResult ActuateDevice(const std::shared_ptr<Kernel::AuxillaryDevice>& device, Capabilities::ActuationAction action) override;
		Capabilities::ActuationResult SetHeaterMode(Kernel::BodyOfWaterIds heater_body, bool enable) override;
		Capabilities::ActuationResult SetCirculationMode(Kernel::CirculationModes mode) override;
		bool CanSetLights() const override { return m_Features.lights && IsEmulationActive() && !m_RefusedByPanel; }
		Capabilities::ActuationResult SetLightLevel(const std::shared_ptr<Kernel::AuxillaryDevice>& light, uint8_t percent) override;
		Capabilities::ActuationResult SetLightColour(const std::shared_ptr<Kernel::AuxillaryDevice>& light, uint8_t position) override;
		Capabilities::ActuationPriority ControllerPriority() const override { return Capabilities::ActuationPriority::High; }

		// Keep only these features. A command that is not complete goes on.
		void LimitFeatures(DirectPanelFeatures features);

		// True when the panel did not do a command that the device sent.
		bool IsRefusedByPanel() const { return m_RefusedByPanel; }

		nlohmann::json DescribeDiagnostics() const override;

	private:
		enum class Stage
		{
			AskForState,       // on/off only: the next heartbeat reply asks for the state
			AwaitState,
			AskForTurn,        // the next heartbeat reply asks for a turn
			AwaitCommandReady,
			AwaitProof,        // the refresh is sent
			AskForReport,      // the command is sent; the next heartbeat reply asks for the status
			AwaitReport
		};

		struct Setpoint
		{
			Kernel::BodyOfWaterIds body{ Kernel::BodyOfWaterIds::Pool };
			uint8_t temperature{ 0 };
			bool is_second{ false };   // the second set point of the pool

			bool IsSameTarget(const Setpoint& other) const { return (body == other.body) && (is_second == other.is_second); }
		};

		struct Switch
		{
			uint8_t id{ 0 };
			bool on{ false };
		};

		struct Light
		{
			uint8_t id{ 0 };
			Messages::AuxSwitchKinds kind{ Messages::AuxSwitchKinds::Dimmer };
			uint8_t value{ 0 };   // 0 is off
		};

		struct LightState
		{
			Messages::AuxSwitchKinds kind{ Messages::AuxSwitchKinds::Dimmer };
			uint8_t level{ 0 };   // of a dimmer, 0 while it is off
			bool is_on{ false };
		};

		// One or two set points, one switch, or one light.
		struct Command
		{
			std::vector<Setpoint> setpoints{};
			std::optional<Switch> power{};
			std::optional<Light> light{};
			Stage stage{ Stage::AskForTurn };
			uint32_t heartbeats{ 0 };
			bool is_status_seen{ false };   // since the refresh was sent
			std::chrono::system_clock::time_point sent_at{};
			std::vector<std::string> sent_ids{};   // for the CommandTracker
		};

		bool CanAcceptCommands() const;
		Capabilities::ActuationResult Queue(const Setpoint& setpoint);
		Capabilities::ActuationResult Queue(const Switch& power);
		Capabilities::ActuationResult Queue(const Light& light);

		void Enter(Stage stage);
		// A panel with one body of water has the two IDs for its own two set points.
		uint8_t SetpointCommandId(const Setpoint& setpoint) const;

		bool IsConfirmed() const;
		// The panel accepts the command to switch the pump or spa mode off, but does it later.
		bool IsHeldByHeaterCooldown() const;
		void Finish(std::string_view outcome);

		// The panel did not do the command: let the next controller do it, where that is safe.
		void HandOver(std::string_view reason);
		bool GiveToNextController(const Setpoint& setpoint);
		template<typename Controller, typename Action>
		bool GiveToNext(CommandKind command, const Action& action);

		// Answer a heartbeat, and move the command on by one stage.
		void AnswerHeartbeat();
		void AnswerIdleHeartbeat();

		// The panel asks which changes it must report.
		void AnswerWhichChanges();

		// The panel reported the state of the main equipment, or of the auxiliaries.
		void OnStates(bool is_auxiliaries);

		void ProcessControllerUpdates() override {}
		void WatchdogTimeoutOccurred() override;
		void DropPendingWork(std::string_view reason) override;

		void Slot_Probe(const Messages::JandyMessage_Probe& msg);
		void Slot_DeviceId(const Messages::IAQMessage_DeviceId& msg);
		void Slot_Heartbeat(const Messages::IAQMessage_Heartbeat& msg);
		void Slot_CommandReady(const Messages::IAQMessage_CommandReady& msg);
		void Slot_Unknown(const Messages::JandyMessage_Unknown& msg);

		// The panel sends these to the page half of this iAqualink, or of a different one.
		void Slot_MainStatus(const Messages::IAQMessage_MainStatus& msg);
		void Slot_AuxStatus(const Messages::IAQMessage_AuxStatus& msg);
		void Slot_PageHalfUnknown(const Messages::JandyMessage_Unknown& msg);

		// Not a shared_ptr: the EquipmentHub owns this device.
		Kernel::EquipmentHub* m_EquipmentHub{ nullptr };
		DirectPanelFeatures m_Features;
		std::optional<Command> m_Command{};
		std::map<uint8_t, bool> m_States{};   // on or off by command ID; cleared before each read
		std::map<uint8_t, LightState> m_Lights{};   // the same, for dimmers and colour lights
		std::set<uint8_t> m_NotRelays{};      // dimmers and colour lights, which other controllers switch
		uint32_t m_Heartbeats{ 0 };
		bool m_CommandsWork{ false };         // the panel did a one-message command
		bool m_AskedForNotices{ false };
		bool m_CancelNotices{ false };        // the panel must report no more changes
		uint32_t m_ChangesQuestions{ 0 };     // the same question, with no heartbeat between
		bool m_NoticesRefused{ false };       // the panel did not take the answer
		bool m_WantMainStatus{ false };
		bool m_WantAuxStatus{ false };
		bool m_RefusedByPanel{ false };
	};

}
// namespace AqualinkAutomate::Devices
