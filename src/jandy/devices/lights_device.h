#pragma once

#include <chrono>
#include <cstdint>
#include <memory>
#include <optional>
#include <utility>

#include "auxillaries/jandy_auxillary_id.h"
#include "devices/jandy_device.h"
#include "devices/jandy_device_types.h"
#include "devices/capabilities/comms_reporting.h"
#include "devices/capabilities/restartable.h"
#include "kernel/data_hub.h"
#include "kernel/hub_locator.h"
#include "messages/iaq/iaq_message_poll.h"
#include "messages/light/light_message_status.h"

namespace AqualinkAutomate::Devices
{

	// LightsDevice handles a Jandy colored-light controller (device ids
	// 0xF0-0xF4).  Following the simple-device pattern (cf. AquariteDevice) it
	// stores the most-recently decoded light state on the device object and
	// surfaces it into the DataHub as an auxillary device (AuxillaryTypes::Light)
	// so the diagnostics / API / MQTT layers can observe it.
	//
	// The panel switches these lights over RS-485, and the app does not send those commands: it
	// only reads. Jandy's manual says to wire the controller to a breaker, not to a relay. When an
	// operator did use an aux relay and names it, the light is linked to it (DrivingRelayTrait) so
	// commands for the light can be sent to the relay.
	class LightsDevice : public JandyDevice, public Capabilities::Restartable, public Capabilities::CommsReporting
	{
		inline static const std::chrono::seconds LIGHTS_TIMEOUT_DURATION{ std::chrono::seconds(30) };

	public:
		using TimestampedState = std::pair<Messages::LightStates, std::chrono::time_point<std::chrono::system_clock>>;
		using TimestampedBrightness = std::pair<uint8_t, std::chrono::time_point<std::chrono::system_clock>>;

	public:
		LightsDevice(const std::shared_ptr<Devices::JandyDeviceType>& device_id, Kernel::HubLocator& hub_locator, std::optional<Auxillaries::JandyAuxillaryIds> driving_relay = std::nullopt);
		~LightsDevice() override = default;

	private:
		void WatchdogTimeoutOccurred() override;

	public:
		nlohmann::json DescribeReadings() const override;

		TimestampedState LightState() const;
		TimestampedBrightness Brightness() const;
		bool IsOn() const;

	private:
		TimestampedState m_LightState{ Messages::LightStates::Unknown, std::chrono::system_clock::now() };
		TimestampedBrightness m_Brightness{ static_cast<uint8_t>(0), std::chrono::system_clock::now() };
		std::shared_ptr<Kernel::DataHub> m_DataHub{ nullptr };
		std::optional<Auxillaries::JandyAuxillaryIds> m_DrivingRelay{ std::nullopt };

		// The reply of a light goes to the controller and does not say which light sent it. It is ours
		// only when the last poll went to us.
		bool m_AwaitingReply{ false };

	private:
		void Slot_Light_Poll(const Messages::IAQMessage_Poll& msg);
		void Slot_Light_Status(const Messages::LightMessage_Status& msg);

		void EnsureLightDeviceExists() const;
		void LinkToDrivingRelay(const std::shared_ptr<Kernel::AuxillaryDevice>& light) const;
		void PushStateToDataHub(const Messages::LightMessage_Status& msg) const;
	};

}
// namespace AqualinkAutomate::Devices
