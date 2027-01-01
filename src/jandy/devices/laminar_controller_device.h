#pragma once

#include <chrono>
#include <memory>
#include <optional>

#include <nlohmann/json.hpp>

#include "devices/jandy_device.h"
#include "devices/jandy_device_types.h"
#include "devices/capabilities/restartable.h"
#include "interfaces/idescribable.h"
#include "kernel/auxillary_devices/auxillary_device.h"
#include "kernel/auxillary_devices/light_description.h"
#include "kernel/data_hub.h"
#include "kernel/hub_locator.h"
#include "messages/aquarite/aquarite_message_percent.h"

namespace AqualinkAutomate::Devices
{

	// The laminar pulse controller (LPC4, address 0x90), read-only. The panel sends it the selected
	// pattern again and again, and it never replies, so the app cannot tell if it is there. The panel
	// does this only when an auxiliary has the label "Laminar Plsr" (docs/alwin32/lpc4-remaux.md).
	//
	// Its entry says if the lights pulse. It does not say if they have power: an auxiliary does that.
	class LaminarControllerDevice : public JandyDevice, public Capabilities::Restartable, public Interfaces::IDescribable
	{
		inline static const std::chrono::seconds LAMINAR_TIMEOUT_DURATION{ std::chrono::seconds(30) };

	public:
		LaminarControllerDevice(const std::shared_ptr<Devices::JandyDeviceType>& device_id, Kernel::HubLocator& hub_locator);
		~LaminarControllerDevice() override = default;

		const std::optional<Kernel::LightPatterns>& Pattern() const;

		// Null while the panel sends no pattern.
		nlohmann::json DescribeDiagnostics() const override;

	private:
		void WatchdogTimeoutOccurred() override;

		// The panel's pattern command has the same number (0x11) as the percentage of a chlorinator.
		void Slot_Pattern(const Messages::AquariteMessage_Percent& msg);

		std::shared_ptr<Kernel::AuxillaryDevice> ResolveLight() const;
		void Publish() const;

		std::optional<Kernel::LightPatterns> m_Pattern;
		std::shared_ptr<Kernel::DataHub> m_DataHub{ nullptr };
	};

}
// namespace AqualinkAutomate::Devices
