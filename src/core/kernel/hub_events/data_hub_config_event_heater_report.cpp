#include <utility>

#include <boost/uuid/uuid_io.hpp>

#include "kernel/hub_events/data_hub_config_event_heater_report.h"

namespace AqualinkAutomate::Kernel
{

	DataHub_ConfigEvent_HeaterReport::DataHub_ConfigEvent_HeaterReport(const boost::uuids::uuid& device_id, std::string_view label, HeaterReports reports) :
		DataHub_ConfigEvent(Hub_EventTypes::HeaterReport),
		m_DeviceId(device_id),
		m_Label(label),
		m_Reports(std::move(reports))
	{
	}

	nlohmann::json DataHub_ConfigEvent_HeaterReport::ToJSON() const
	{
		nlohmann::json j;

		j["device_id"] = boost::uuids::to_string(m_DeviceId);
		j["label"] = m_Label;
		WriteHeaterReports(j, m_Reports);

		return j;
	}

}
// namespace AqualinkAutomate::Kernel
