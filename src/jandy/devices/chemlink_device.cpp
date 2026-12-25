#include <format>
#include <source_location>
#include <utility>

#include "devices/chemlink_device.h"
#include "devices/device_status.h"
#include "logging/logging.h"
#include "profiling/factories/profiling_unit_factory.h"

using namespace AqualinkAutomate::Logging;

namespace AqualinkAutomate::Devices
{
	ChemlinkDevice::ChemlinkDevice(const std::shared_ptr<Devices::JandyDeviceType>& device_id, Kernel::HubLocator& hub_locator) :
		JandyDevice(device_id),
		Capabilities::Restartable(CHEMLINK_TIMEOUT_DURATION),
		Capabilities::CommsReporting(Capabilities::CommsDeviceKind::ChemistryController, device_id->Id()()),
		m_DataHub(hub_locator.Find<Kernel::DataHub>())
	{
		// The slots cannot filter on our id: a reply goes to the panel, and a request to a different
		// ChemLink ends our turn to reply. The request has the same command (0x02) as the status
		// that the panel sends to its keypads.
		m_SlotManager.RegisterSlot<Messages::JandyMessage_Status>([this](const Messages::JandyMessage_Status& msg) { Slot_Chemlink_Request(msg); });
		m_SlotManager.RegisterSlot<Messages::ChemlinkMessage_Response>([this](const Messages::ChemlinkMessage_Response& msg) { Slot_Chemlink_Response(msg); });
	}

	void ChemlinkDevice::WatchdogTimeoutOccurred()
	{
		LogWarning(Channel::Devices, [this]() { return std::format("Chemlink (0x{:02x}): Watchdog timeout occurred - marking device as having lost communications.", DeviceId().Id()()); });

		Status(Devices::DeviceStatus_LostComms{});
		ReportCommsLost();

		const bool had_readings = m_ORPMillivolts.has_value() || m_pH.has_value();
		m_ORPMillivolts.reset();
		m_pH.reset();

		if (had_readings && m_DataHub)
		{
			// Zero is "not known" for all users of these two values.
			m_DataHub->ORP(Kernel::ORP(0.0));
			m_DataHub->pH(Kernel::pH(0.0F));
		}
	}

	const std::optional<uint16_t>& ChemlinkDevice::ORPMillivolts() const
	{
		return m_ORPMillivolts;
	}

	const std::optional<float>& ChemlinkDevice::pH() const
	{
		return m_pH;
	}

	void ChemlinkDevice::Slot_Chemlink_Request(const Messages::JandyMessage_Status& msg)
	{
		// The watchdog is not kicked here: the panel also asks for a ChemLink that does not exist.
		m_AwaitingReply = (msg.Destination().Id() == DeviceId().Id());
	}

	void ChemlinkDevice::Slot_Chemlink_Response(const Messages::ChemlinkMessage_Response& msg)
	{
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("ChemlinkDevice::Slot_Chemlink_Response", std::source_location::current());

		if (!std::exchange(m_AwaitingReply, false) || !msg.ORPMillivolts().has_value() || !msg.pH().has_value())
		{
			return;
		}

		LogDebug(Channel::Devices, [this, &msg]() { return std::format("Chemlink (0x{:02x}): {}", DeviceId().Id()(), msg.ToString()); });

		m_ORPMillivolts = msg.ORPMillivolts();
		m_pH = msg.pH();

		if (m_DataHub)
		{
			m_DataHub->ORP(Kernel::ORP(static_cast<double>(m_ORPMillivolts.value())));
			m_DataHub->pH(Kernel::pH(m_pH.value()));
		}

		Status(Devices::DeviceStatus_Normal{});
		Restartable::Kick();
		ReportCommsActive();
	}

}
// namespace AqualinkAutomate::Devices
