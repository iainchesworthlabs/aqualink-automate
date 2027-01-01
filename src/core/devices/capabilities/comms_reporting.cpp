#include <format>

#include "devices/capabilities/comms_reporting.h"

namespace AqualinkAutomate::Devices::Capabilities
{

	std::string_view CommsDeviceKindKey(CommsDeviceKind kind)
	{
		switch (kind)
		{
		case CommsDeviceKind::Chlorinator:         return "chlorinator";
		case CommsDeviceKind::Heater:              return "heater";
		case CommsDeviceKind::ChemistryController: return "chemistry_controller";
		case CommsDeviceKind::Light:               return "light";
		case CommsDeviceKind::Pump:                return "pump";
		case CommsDeviceKind::Controller:          return "controller";
		default:                                   return "unknown";
		}
	}

	std::string_view CommsDeviceKindName(CommsDeviceKind kind)
	{
		switch (kind)
		{
		case CommsDeviceKind::Chlorinator:         return "Chlorinator";
		case CommsDeviceKind::Heater:              return "Heater";
		case CommsDeviceKind::ChemistryController: return "Chemistry controller";
		case CommsDeviceKind::Light:               return "Light";
		case CommsDeviceKind::Pump:                return "Pump";
		case CommsDeviceKind::Controller:          return "Controller";
		default:                                   return "Device";
		}
	}

	bool MayBeSilentWithoutFilterPump(CommsDeviceKind kind)
	{
		switch (kind)
		{
		case CommsDeviceKind::Chlorinator:
		case CommsDeviceKind::Heater:
		case CommsDeviceKind::ChemistryController:
			return true;
		default:
			return false;
		}
	}

	CommsReporting::CommsReporting(CommsDeviceKind kind, std::uint8_t bus_id) :
		m_CommsKind(kind),
		m_CommsBusId(bus_id)
	{
	}

	std::string CommsReporting::CommsBusId() const
	{
		return std::format("0x{:02x}", m_CommsBusId);
	}

	nlohmann::json CommsReporting::DescribeReadings() const
	{
		return nlohmann::json::object();
	}

	void CommsReporting::ReportCommsActive()
	{
		m_CommsState = CommsState::Active;
	}

	void CommsReporting::ReportCommsLost()
	{
		if (CommsState::NeverHeard != m_CommsState)
		{
			m_CommsState = CommsState::Lost;
		}
	}

}
// namespace AqualinkAutomate::Devices::Capabilities
