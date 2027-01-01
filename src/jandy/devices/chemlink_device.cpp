#include <format>
#include <source_location>
#include <utility>

#include "devices/chemlink_device.h"
#include "devices/device_status.h"
#include "logging/logging.h"
#include "messages/jandy_message_ack.h"
#include "messages/jandy_message_status.h"
#include "messages/jandy_message_unknown.h"
#include "profiling/factories/profiling_unit_factory.h"

using namespace AqualinkAutomate::Logging;

namespace AqualinkAutomate::Devices
{
	ChemlinkDevice::ChemlinkDevice(const std::shared_ptr<Devices::JandyDeviceType>& device_id, Kernel::HubLocator& hub_locator, bool request_seen) :
		JandyDevice(device_id),
		Capabilities::Restartable(CHEMLINK_TIMEOUT_DURATION),
		Capabilities::CommsReporting(Capabilities::CommsDeviceKind::ChemistryController, device_id->Id()()),
		m_DataHub(hub_locator.Find<Kernel::DataHub>()),
		m_AwaitingReply(request_seen)
	{
		// The slots cannot filter on our id: a reply goes to the panel, and a request to a different
		// ChemLink ends our turn to reply. The app knows the requests by other names: 0x01 (pH
		// settings) is an acknowledgement, 0x02 (readings) is a keypad status, and 0x20 (ORP settings)
		// has no name.
		m_SlotManager.RegisterSlot<Messages::JandyMessage_Status>([this](const Messages::JandyMessage_Status& msg) { Slot_Chemlink_Request(msg); });
		m_SlotManager.RegisterSlot<Messages::JandyMessage_Ack>([this](const Messages::JandyMessage_Ack& msg) { Slot_Chemlink_Request(msg); });
		m_SlotManager.RegisterSlot<Messages::JandyMessage_Unknown>([this](const Messages::JandyMessage_Unknown& msg) { Slot_Chemlink_Request(msg); });
		m_SlotManager.RegisterSlot<Messages::ChemlinkMessage_Response>([this](const Messages::ChemlinkMessage_Response& msg) { Slot_Chemlink_Response(msg); });
		m_SlotManager.RegisterSlot<Messages::ChemlinkMessage_Settings>([this](const Messages::ChemlinkMessage_Settings& msg) { Slot_Chemlink_Settings(msg); });
	}

	nlohmann::json ChemlinkDevice::DescribeReadings() const
	{
		nlohmann::json readings = nlohmann::json::object();
		if (m_ORPMillivolts.has_value())
		{
			readings["orp_mv"] = *m_ORPMillivolts;
		}
		if (m_pH.has_value())
		{
			readings["ph"] = *m_pH;
		}
		return readings;
	}

	void ChemlinkDevice::WatchdogTimeoutOccurred()
	{
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("ChemlinkDevice::WatchdogTimeoutOccurred", std::source_location::current());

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

		if (m_Settings.has_value())
		{
			m_Settings.reset();
			if (m_DataHub)
			{
				m_DataHub->ChemistryController(m_Settings);
			}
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

	const std::optional<Kernel::ChemistryControllerSettings>& ChemlinkDevice::Settings() const
	{
		return m_Settings;
	}

	std::optional<Kernel::ChemistryControllerSettings> ChemlinkDevice::SettingsOrLastKnown() const
	{
		if (m_Settings.has_value() || !m_DataHub || !m_DataHub->LastKnownChemistryController().has_value())
		{
			return m_Settings;
		}
		return m_DataHub->LastKnownChemistryController()->AsCached();
	}

	void ChemlinkDevice::Slot_Chemlink_Request(const Messages::JandyMessage& msg)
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

			if (!m_Settings.has_value())
			{
				m_Settings = SettingsOrLastKnown();
				m_DataHub->ChemistryController(m_Settings);
			}
		}

		Status(Devices::DeviceStatus_Normal{});
		Restartable::Kick();
		ReportCommsActive();
	}

	void ChemlinkDevice::Slot_Chemlink_Settings(const Messages::ChemlinkMessage_Settings& msg)
	{
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("ChemlinkDevice::Slot_Chemlink_Settings", std::source_location::current());

		// The panel sends changed settings to our id. A reply goes to the panel.
		const bool is_ours = (msg.Destination().Id() == DeviceId().Id()) || std::exchange(m_AwaitingReply, false);
		if (!is_ours || (!msg.Orp().has_value() && !msg.Ph().has_value()))
		{
			return;
		}

		LogDebug(Channel::Devices, [this, &msg]() { return std::format("Chemlink (0x{:02x}): {}", DeviceId().Id()(), msg.ToString()); });

		// The ORP and the pH settings come in separate replies.
		auto settings = SettingsOrLastKnown().value_or(Kernel::ChemistryControllerSettings{});
		if (msg.Orp().has_value())
		{
			settings.Orp = msg.Orp();
		}
		if (msg.Ph().has_value())
		{
			settings.Ph = msg.Ph();
		}
		m_Settings = settings;

		if (m_DataHub)
		{
			m_DataHub->ChemistryController(m_Settings);
		}

		Status(Devices::DeviceStatus_Normal{});
		Restartable::Kick();
		ReportCommsActive();
	}

}
// namespace AqualinkAutomate::Devices
