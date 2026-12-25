#pragma once

#include <chrono>
#include <cstdint>
#include <memory>
#include <optional>

#include "devices/jandy_device.h"
#include "devices/jandy_device_types.h"
#include "devices/capabilities/comms_reporting.h"
#include "devices/capabilities/restartable.h"
#include "kernel/data_hub.h"
#include "kernel/hub_locator.h"
#include "messages/chemlink/chemlink_message_response.h"
#include "messages/jandy_message_status.h"

namespace AqualinkAutomate::Devices
{

	// A Jandy ChemLink chemistry controller. Listens to the panel and the ChemLink, and copies the
	// ORP and pH that the ChemLink reports to the DataHub.
	class ChemlinkDevice : public JandyDevice, public Capabilities::Restartable, public Capabilities::CommsReporting
	{
		inline static const std::chrono::seconds CHEMLINK_TIMEOUT_DURATION{ std::chrono::seconds(30) };

	public:
		ChemlinkDevice(const std::shared_ptr<Devices::JandyDeviceType>& device_id, Kernel::HubLocator& hub_locator);
		~ChemlinkDevice() override = default;

		// What the ChemLink reported last. Empty until it replies, and after it stops replying.
		const std::optional<uint16_t>& ORPMillivolts() const;
		const std::optional<float>& pH() const;

	private:
		void WatchdogTimeoutOccurred() override;

		void Slot_Chemlink_Request(const Messages::JandyMessage_Status& msg);
		void Slot_Chemlink_Response(const Messages::ChemlinkMessage_Response& msg);

	private:
		std::shared_ptr<Kernel::DataHub> m_DataHub;
		std::optional<uint16_t> m_ORPMillivolts;
		std::optional<float> m_pH;

		// A ChemLink replies to the panel, so its reply does not say which one sent it. It is ours
		// only when the last request for readings went to us.
		bool m_AwaitingReply{ false };
	};

}
// namespace AqualinkAutomate::Devices
