#include <format>
#include <source_location>
#include <string>
#include <utility>

#include "devices/device_status.h"
#include "devices/epump_device.h"
#include "kernel/auxillary_devices/pump_readings.h"
#include "kernel/auxillary_devices/stable_id.h"
#include "kernel/auxillary_traits/auxillary_traits_helpers.h"
#include "kernel/auxillary_traits/auxillary_traits_types.h"
#include "logging/logging.h"
#include "profiling/factories/profiling_unit_factory.h"

using namespace AqualinkAutomate::Logging;
using namespace AqualinkAutomate::Kernel::AuxillaryTraitsTypes;

namespace AqualinkAutomate::Devices
{
	EPumpDevice::EPumpDevice(const std::shared_ptr<Devices::JandyDeviceType>& device_id, Kernel::HubLocator& hub_locator) :
		JandyDevice(device_id),
		Capabilities::Restartable(EPUMP_TIMEOUT_DURATION),
		Capabilities::CommsReporting(Capabilities::CommsDeviceKind::Pump, device_id->Id()()),
		m_DataHub(hub_locator.Find<Kernel::DataHub>())
	{
		// No slot can filter on our id: replies go to the panel, and a request to a different pump
		// ends our turn to reply.
		m_SlotManager.RegisterSlot<Messages::EPumpMessage_RPM>([this](const Messages::EPumpMessage_RPM& msg) { Slot_EPump_RPM(msg); });
		m_SlotManager.RegisterSlot<Messages::EPumpMessage_Watts>([this](const Messages::EPumpMessage_Watts& msg) { Slot_EPump_Watts(msg); });
		m_SlotManager.RegisterSlot<Messages::EPumpMessage_Stop>([this](const Messages::EPumpMessage_Stop& msg) { Slot_EPump_Stop(msg); });
		m_SlotManager.RegisterSlot<Messages::EPumpMessage_Status>([this](const Messages::EPumpMessage_Status& msg) { Slot_EPump_Status(msg); });
	}

	const std::optional<uint16_t>& EPumpDevice::ReportedRPM() const
	{
		return m_RPM;
	}

	const std::optional<uint16_t>& EPumpDevice::ReportedWatts() const
	{
		return m_Watts;
	}

	nlohmann::json EPumpDevice::DescribeReadings() const
	{
		nlohmann::json readings = nlohmann::json::object();
		if (m_RPM.has_value())
		{
			readings["rpm"] = *m_RPM;
		}
		if (m_Watts.has_value())
		{
			readings["watts"] = *m_Watts;
		}
		return readings;
	}

	void EPumpDevice::WatchdogTimeoutOccurred()
	{
		LogWarning(Channel::Devices, [this]() { return std::format("ePump (0x{:02x}): Watchdog timeout occurred - marking device as having lost communications.", DeviceId().Id()()); });

		Status(Devices::DeviceStatus_LostComms{});
		ReportCommsLost();

		const bool had_replied = m_RPM.has_value() || m_Watts.has_value();
		m_RPM.reset();
		m_Watts.reset();

		if (had_replied)
		{
			Publish();
		}
	}

	void EPumpDevice::NoteRequest(const Messages::EPumpMessage& msg, uint8_t command)
	{
		// The watchdog is not kicked here: the panel also sends requests to pumps that do not exist.
		m_AwaitingReplyTo = (msg.Destination().Id() == DeviceId().Id()) ? std::optional{ command } : std::nullopt;
	}

	void EPumpDevice::Slot_EPump_RPM(const Messages::EPumpMessage_RPM& msg)
	{
		NoteRequest(msg, Messages::EPumpMessage_Status::SUBCOMMAND_SPEED);
	}

	void EPumpDevice::Slot_EPump_Watts(const Messages::EPumpMessage_Watts& msg)
	{
		NoteRequest(msg, Messages::EPumpMessage_Status::SUBCOMMAND_VALUE);
	}

	void EPumpDevice::Slot_EPump_Stop(const Messages::EPumpMessage_Stop& msg)
	{
		m_AwaitingReplyTo.reset();

		// While the pump is off, the panel does not send its speed, so this is the only sign of it.
		// A pump that never replied can be one that does not exist.
		const bool has_replied = m_RPM.has_value() || m_Watts.has_value();
		if ((msg.Destination().Id() != DeviceId().Id()) || !has_replied || (0 == m_RPM))
		{
			return;
		}

		m_RPM = static_cast<uint16_t>(0);
		Publish();
	}

	void EPumpDevice::Slot_EPump_Status(const Messages::EPumpMessage_Status& msg)
	{
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("EPumpDevice::Slot_EPump_Status", std::source_location::current());

		if (std::exchange(m_AwaitingReplyTo, std::nullopt) != msg.SubCommand())
		{
			return;
		}

		LogDebug(Channel::Devices, [this, &msg]() { return std::format("ePump (0x{:02x}): {}", DeviceId().Id()(), msg.ToString()); });

		if (msg.RPM().has_value())
		{
			m_RPM = msg.RPM();
		}

		if (msg.Watts().has_value())
		{
			m_Watts = msg.Watts();
		}

		if (msg.RPM().has_value() || msg.Watts().has_value())
		{
			Publish();
		}

		Status(Devices::DeviceStatus_Normal{});
		Restartable::Kick();
		ReportCommsActive();
	}

	std::shared_ptr<Kernel::AuxillaryDevice> EPumpDevice::ResolvePumpDevice()
	{
		if (!m_DataHub)
		{
			return nullptr;
		}

		// The id comes from the bus address, so the pump keeps its identity and its history across
		// restarts, and matches an entry that the equipment cache restored.
		const uint8_t address = DeviceId().Id()();
		const auto stable_id = Kernel::DeriveStableUuid(std::format("jandy:epump:{:02x}", address));

		auto device = m_DataHub->Devices.FindById(stable_id);
		if (nullptr == device)
		{
			device = std::make_shared<Kernel::AuxillaryDevice>(stable_id);
			device->AuxillaryTraits.Set(AuxillaryTypeTrait{}, AuxillaryTypes::Pump);
			device->AuxillaryTraits.Set(LabelTrait{}, std::format("Jandy ePump 0x{:02x}", address));
			device->AuxillaryTraits.Set(PumpStatusTrait{}, Kernel::PumpStatuses::Unknown);

			// The panel can use a pump for the filter or for an auxiliary, and the bus does not
			// tell which. As a filter pump, this entry would hide the "Filter Pump" of the panel.
			device->AuxillaryTraits.Set(PumpTypeTrait{}, Kernel::PumpTypes::Unknown);
			m_DataHub->Devices.Add(device);
		}

		// Set for a restored entry too: the cache does not keep the kind of pump.
		device->AuxillaryTraits.Set(PumpSpeedTrait{}, Kernel::PumpSpeeds::VariableSpeed);

		return device;
	}

	void EPumpDevice::Publish()
	{
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("EPumpDevice::Publish", std::source_location::current());

		auto device = ResolvePumpDevice();
		if (nullptr == device)
		{
			return;
		}

		auto pump_status = Kernel::PumpStatuses::Unknown;
		if (m_RPM.has_value())
		{
			pump_status = (0 == m_RPM) ? Kernel::PumpStatuses::Off : Kernel::PumpStatuses::Running;
		}
		device->AuxillaryTraits.Set(PumpStatusTrait{}, pump_status);

		std::optional<Kernel::PumpReadings> readings;
		if (m_RPM.has_value() || m_Watts.has_value())
		{
			readings = Kernel::PumpReadings{ .RPM = m_RPM, .PowerWatts = m_Watts, .Flow = std::nullopt, .UpdatedAt = std::chrono::system_clock::now() };
		}
		m_DataHub->UpdatePumpReadings(device, readings);

		m_DataHub->EmitButtonStateChange(device->Id(), ConvertStatusToString(*device), device->AuxillaryTraits.TryGet(LabelTrait{}).value_or(std::string{}));
	}

}
// namespace AqualinkAutomate::Devices
