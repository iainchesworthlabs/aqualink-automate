#pragma once

#include <array>
#include <cstddef>
#include <memory>
#include <optional>

#include <nlohmann/json.hpp>

#include "devices/jandy_device.h"
#include "devices/jandy_device_types.h"
#include "devices/serial_adapter/serial_adapter_lights.h"
#include "interfaces/idescribable.h"
#include "kernel/data_hub.h"
#include "kernel/hub_locator.h"
#include "messages/jandy_message_status.h"

namespace AqualinkAutomate::Devices
{

	// A remote power center: a board with up to eight relays, on panels with more than eight relays.
	// Address 0x28 has Aux B1 to B8, 0x29 has Aux C1 to C8, and 0x2A has Aux D1 to D8.
	//
	// The controller sends the state of the relays to the board, and this device copies it to the
	// auxillaries. This gives the state of the relays that have no light on the panel itself. It
	// changes only auxillaries that the app found by other means: a controller can also send this
	// message for a board that it does not have.
	class RemotePowerCenterDevice : public JandyDevice, public Interfaces::IDescribable
	{
	public:
		static constexpr std::size_t RELAYS{ 8 };

		// The first light of the message is not a relay (it was always on), and the use of the next
		// two is not known. This comes from logs of the AqualinkD project.
		static constexpr std::size_t FIRST_RELAY_LIGHT{ 4 };

	public:
		RemotePowerCenterDevice(const std::shared_ptr<Devices::JandyDeviceType>& device_id, Kernel::HubLocator& hub_locator);
		~RemotePowerCenterDevice() override = default;

		// Null until the board answers the controller.
		nlohmann::json DescribeDiagnostics() const override;

	private:
		void Slot_Status(const Messages::JandyMessage_Status& msg);

	private:
		std::shared_ptr<Kernel::DataHub> m_DataHub;

		// The panel sends the message again and again. Other sources also report the auxillaries, so
		// act only when a light changes.
		std::array<std::optional<SerialAdapter::LightState>, RELAYS> m_AppliedLights{};

		// What the controller last sent for each relay, also if the app does not know its auxillary.
		std::array<bool, RELAYS> m_RelaysOn{};
	};

}
// namespace AqualinkAutomate::Devices
