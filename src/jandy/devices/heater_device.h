#pragma once

#include <chrono>
#include <cstdint>
#include <memory>
#include <optional>
#include <utility>

#include "devices/jandy_device.h"
#include "devices/jandy_device_types.h"
#include "devices/capabilities/comms_reporting.h"
#include "devices/capabilities/heater_reporting.h"
#include "devices/capabilities/restartable.h"
#include "kernel/auxillary_devices/heater_report.h"
#include "kernel/data_hub.h"
#include "kernel/hub_locator.h"
#include "messages/heater/heater_message_request.h"
#include "messages/heater/heater_message_status.h"

namespace AqualinkAutomate::Devices
{

	class HeaterDevice : public JandyDevice, public Capabilities::Restartable, public Capabilities::CommsReporting, public Capabilities::HeaterReporting
	{
		inline static const std::chrono::seconds HEATER_TIMEOUT_DURATION{ std::chrono::seconds(30) };

	public:
		using TimestampedMode = std::pair<Messages::HeaterOperatingModes, std::chrono::time_point<std::chrono::system_clock>>;
		using TimestampedTemp = std::pair<uint8_t, std::chrono::time_point<std::chrono::system_clock>>;

	public:
		HeaterDevice(const std::shared_ptr<Devices::JandyDeviceType>& device_id, Kernel::HubLocator& hub_locator);
		~HeaterDevice() override = default;

	private:
		void WatchdogTimeoutOccurred() override;

	public:
		nlohmann::json DescribeReadings() const override;

		TimestampedMode OperatingMode() const;
		TimestampedTemp PoolSetpoint() const;
		TimestampedTemp SpaSetpoint() const;
		TimestampedTemp WaterTemperature() const;

		const std::optional<Kernel::HeaterReport>& Report() const override;
		bool IsHeatPump() const override;

	private:
		TimestampedMode m_OperatingMode;
		TimestampedTemp m_PoolSetpoint;
		TimestampedTemp m_SpaSetpoint;
		TimestampedTemp m_WaterTemperature;
		std::optional<Kernel::HeaterReport> m_Report;

	private:
		void Slot_Heater_Request(const Messages::HeaterMessage_Request& msg);
		void Slot_Heater_Status(const Messages::HeaterMessage_Status& msg);

		// Copies m_Report to each panel heater entry this unit serves.
		void PublishReport();
		bool Serves(const Kernel::AuxillaryDevice& panel_heater) const;
		// False if the last request of the panel was for the other body of water.
		bool IsRequestedFor(const Kernel::AuxillaryDevice& panel_heater) const;

	private:
		std::shared_ptr<Kernel::DataHub> m_DataHub;

		// A heater replies to the master, so its reply does not say which heater sent it. It is
		// ours only when the master's latest heater request was addressed to us.
		bool m_AwaitingStatus{ false };
	};

}
// namespace AqualinkAutomate::Devices
