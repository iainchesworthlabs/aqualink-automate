#include <utility>

#include <boost/uuid/uuid_io.hpp>

#include "kernel/hub_events/data_hub_config_event_pump_readings.h"

namespace AqualinkAutomate::Kernel
{

	DataHub_ConfigEvent_PumpReadings::DataHub_ConfigEvent_PumpReadings(const boost::uuids::uuid& device_id, std::string_view label, std::optional<PumpReadings> readings) :
		DataHub_ConfigEvent(Hub_EventTypes::PumpReadings),
		m_DeviceId(device_id),
		m_Label(label),
		m_Readings(std::move(readings))
	{
	}

	boost::uuids::uuid DataHub_ConfigEvent_PumpReadings::DeviceId() const
	{
		return m_DeviceId;
	}

	std::string_view DataHub_ConfigEvent_PumpReadings::Label() const
	{
		return m_Label;
	}

	const std::optional<PumpReadings>& DataHub_ConfigEvent_PumpReadings::Readings() const
	{
		return m_Readings;
	}

	nlohmann::json DataHub_ConfigEvent_PumpReadings::ToJSON() const
	{
		nlohmann::json j;

		j["device_id"] = boost::uuids::to_string(m_DeviceId);
		j["label"] = m_Label;
		WritePumpReadings(j, m_Readings);

		return j;
	}

}
// namespace AqualinkAutomate::Kernel
