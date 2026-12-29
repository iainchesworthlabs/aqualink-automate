#include <boost/uuid/uuid_io.hpp>

#include "kernel/hub_events/data_hub_config_event_light_pattern.h"

namespace AqualinkAutomate::Kernel
{

	DataHub_ConfigEvent_LightPattern::DataHub_ConfigEvent_LightPattern(const boost::uuids::uuid& device_id, std::string_view label, std::optional<LightPatterns> pattern) :
		DataHub_ConfigEvent(Hub_EventTypes::LightPattern),
		m_DeviceId(device_id),
		m_Label(label),
		m_Pattern(pattern)
	{
	}

	nlohmann::json DataHub_ConfigEvent_LightPattern::ToJSON() const
	{
		nlohmann::json j;

		j["device_id"] = boost::uuids::to_string(m_DeviceId);
		j["label"] = m_Label;
		WriteLightPattern(j, m_Pattern);

		return j;
	}

}
// namespace AqualinkAutomate::Kernel
