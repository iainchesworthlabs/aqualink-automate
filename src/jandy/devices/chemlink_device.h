#pragma once

#include <chrono>
#include <cstdint>
#include <memory>
#include <optional>

#include "devices/jandy_device.h"
#include "devices/jandy_device_types.h"
#include "devices/capabilities/comms_reporting.h"
#include "devices/capabilities/restartable.h"
#include "kernel/chemistry_controller_settings.h"
#include "kernel/data_hub.h"
#include "kernel/hub_locator.h"
#include "messages/chemlink/chemlink_message_response.h"
#include "messages/chemlink/chemlink_message_settings.h"
#include "messages/jandy_message.h"

namespace AqualinkAutomate::Devices
{

	// A Jandy ChemLink chemistry controller. Listens to the panel and the ChemLink, and copies the
	// readings and the settings that the ChemLink reports to the DataHub. It sends nothing.
	class ChemlinkDevice : public JandyDevice, public Capabilities::Restartable, public Capabilities::CommsReporting
	{
		inline static const std::chrono::seconds CHEMLINK_TIMEOUT_DURATION{ std::chrono::seconds(30) };

	public:
		// request_seen: the panel already sent the ChemLink a request. The app adds this device on the
		// first request, so the slots see only the ones after it. The first is the one for the ORP
		// settings, and the panel does not repeat it.
		ChemlinkDevice(const std::shared_ptr<Devices::JandyDeviceType>& device_id, Kernel::HubLocator& hub_locator, bool request_seen = false);
		~ChemlinkDevice() override = default;

		nlohmann::json DescribeReadings() const override;

		// What the ChemLink reported last. Empty until it replies, and after it stops replying.
		const std::optional<uint16_t>& ORPMillivolts() const;
		const std::optional<float>& pH() const;
		const std::optional<Kernel::ChemistryControllerSettings>& Settings() const;

	private:
		void WatchdogTimeoutOccurred() override;

		void Slot_Chemlink_Request(const Messages::JandyMessage& msg);
		void Slot_Chemlink_Response(const Messages::ChemlinkMessage_Response& msg);
		void Slot_Chemlink_Settings(const Messages::ChemlinkMessage_Settings& msg);

		// Our settings, or else the last known ones, for example from before a restart of the app.
		std::optional<Kernel::ChemistryControllerSettings> SettingsOrLastKnown() const;

	private:
		std::shared_ptr<Kernel::DataHub> m_DataHub;
		std::optional<uint16_t> m_ORPMillivolts;
		std::optional<float> m_pH;
		std::optional<Kernel::ChemistryControllerSettings> m_Settings;

		// A ChemLink replies to the panel, so its reply does not say which one sent it. It is ours
		// only when the last request went to us.
		bool m_AwaitingReply{ false };
	};

}
// namespace AqualinkAutomate::Devices
