#include <format>
#include <functional>
#include <source_location>

#include "devices/device_status.h"
#include "devices/epump_device.h"
#include "logging/logging.h"
#include "profiling/factories/profiling_unit_factory.h"

using namespace AqualinkAutomate::Logging;

namespace AqualinkAutomate::Devices
{
	EPumpDevice::EPumpDevice(const std::shared_ptr<Devices::JandyDeviceType>& device_id) :
		JandyDevice(device_id),
		Capabilities::Restartable(EPUMP_TIMEOUT_DURATION),
		m_RPM(std::make_pair(0, std::chrono::system_clock::now())),
		m_Watts(std::make_pair(0, std::chrono::system_clock::now()))
	{
		m_SlotManager.RegisterSlot_FilterByDeviceId<Messages::EPumpMessage_Status>(std::bind_front(&EPumpDevice::Slot_EPump_Status, this), (*device_id)());
		m_SlotManager.RegisterSlot_FilterByDeviceId<Messages::EPumpMessage_RPM>(std::bind_front(&EPumpDevice::Slot_EPump_RPM, this), (*device_id)());
		m_SlotManager.RegisterSlot_FilterByDeviceId<Messages::EPumpMessage_Watts>(std::bind_front(&EPumpDevice::Slot_EPump_Watts, this), (*device_id)());
	}

	void EPumpDevice::WatchdogTimeoutOccurred()
	{
		LogWarning(Channel::Devices, [this]() { return std::format("ePump (0x{:02x}): Watchdog timeout occurred - marking device as having lost communications.", DeviceId().Id()()); });

		Status(Devices::DeviceStatus_LostComms{});
	}

	EPumpDevice::TimestampedRPM EPumpDevice::ReportedRPM() const
	{
		return m_RPM;
	}

	EPumpDevice::TimestampedWatts EPumpDevice::ReportedWatts() const
	{
		return m_Watts;
	}

	void EPumpDevice::Slot_EPump_Status(const Messages::EPumpMessage_Status& msg)
	{
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("EPumpDevice::Slot_EPump_Status", std::source_location::current());

		LogDebug(Channel::Devices, [&msg]() { return std::format("ePump device received a EPumpMessage_Status signal. SubCommand: 0x{:02x}", msg.SubCommand()); });

		// Kick the watchdog to indicate that this device is alive.
		Restartable::Kick();
	}

	void EPumpDevice::Slot_EPump_RPM(const Messages::EPumpMessage_RPM& msg)
	{
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("EPumpDevice::Slot_EPump_RPM", std::source_location::current());

		LogDebug(Channel::Devices, [&msg]() { return std::format("ePump device received a EPumpMessage_RPM signal. RPM: {}", msg.RPM()); });
		m_RPM = std::make_pair(msg.RPM(), std::chrono::system_clock::now());

		// Kick the watchdog to indicate that this device is alive.
		Restartable::Kick();
	}

	void EPumpDevice::Slot_EPump_Watts(const Messages::EPumpMessage_Watts& msg)
	{
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("EPumpDevice::Slot_EPump_Watts", std::source_location::current());

		LogDebug(Channel::Devices, [&msg]() { return std::format("ePump device received a EPumpMessage_Watts signal. Watts: {}", msg.Watts()); });
		m_Watts = std::make_pair(msg.Watts(), std::chrono::system_clock::now());

		// Kick the watchdog to indicate that this device is alive.
		Restartable::Kick();
	}

}
// namespace AqualinkAutomate::Devices
