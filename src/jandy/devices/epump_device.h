#pragma once

#include <chrono>
#include <cstdint>
#include <memory>
#include <optional>

#include <boost/uuid/uuid.hpp>

#include "devices/jandy_device.h"
#include "devices/jandy_device_types.h"
#include "devices/capabilities/comms_reporting.h"
#include "devices/capabilities/restartable.h"
#include "kernel/auxillary_devices/auxillary_device.h"
#include "kernel/data_hub.h"
#include "kernel/hub_locator.h"
#include "messages/epump/epump_message_rpm.h"
#include "messages/epump/epump_message_status.h"
#include "messages/epump/epump_message_stop.h"
#include "messages/epump/epump_message_watts.h"

namespace AqualinkAutomate::Devices
{

	// A Jandy variable-speed pump. Listens to the panel and the pump, and shows the speed and power
	// that the pump reports as a pump in the DataHub.
	class EPumpDevice : public JandyDevice, public Capabilities::Restartable, public Capabilities::CommsReporting
	{
		inline static const std::chrono::seconds EPUMP_TIMEOUT_DURATION{ std::chrono::seconds(30) };

	public:
		EPumpDevice(const std::shared_ptr<Devices::JandyDeviceType>& device_id, Kernel::HubLocator& hub_locator);
		~EPumpDevice() override = default;

		nlohmann::json DescribeReadings() const override;

		// What the pump reported last. Empty until it replies, and after it stops replying.
		const std::optional<uint16_t>& ReportedRPM() const;
		const std::optional<uint16_t>& ReportedWatts() const;

	private:
		void WatchdogTimeoutOccurred() override;

		void Slot_EPump_RPM(const Messages::EPumpMessage_RPM& msg);
		void Slot_EPump_Watts(const Messages::EPumpMessage_Watts& msg);
		void Slot_EPump_Stop(const Messages::EPumpMessage_Stop& msg);
		void Slot_EPump_Status(const Messages::EPumpMessage_Status& msg);

		void NoteRequest(const Messages::EPumpMessage& msg, uint8_t command);

		// The pump entry in the DataHub, made when the pump replies for the first time.
		std::shared_ptr<Kernel::AuxillaryDevice> ResolvePumpDevice();
		void Publish();

	private:
		std::shared_ptr<Kernel::DataHub> m_DataHub;
		std::optional<uint16_t> m_RPM;
		std::optional<uint16_t> m_Watts;

		// A pump replies to the panel, and its reply does not say which pump sent it. It is ours
		// only when it answers the last request, and that request went to us. This is the command
		// of that request, or empty.
		std::optional<uint8_t> m_AwaitingReplyTo;
	};

}
// namespace AqualinkAutomate::Devices
