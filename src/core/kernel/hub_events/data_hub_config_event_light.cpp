#include <boost/uuid/uuid_io.hpp>

#include "kernel/hub_events/data_hub_config_event_light.h"

namespace AqualinkAutomate::Kernel
{

	DataHub_ConfigEvent_Light::DataHub_ConfigEvent_Light(const boost::uuids::uuid& device_id, std::string_view label, const LightDescription& light) :
		DataHub_ConfigEvent(Hub_EventTypes::Light),
		m_DeviceId(device_id),
		m_Label(label),
		m_Light(light)
	{
	}

	nlohmann::json DataHub_ConfigEvent_Light::ToJSON() const
	{
		nlohmann::json j;

		j["device_id"] = boost::uuids::to_string(m_DeviceId);
		j["label"] = m_Label;
		WriteLightDescription(j, m_Light);

		return j;
	}

}
// namespace AqualinkAutomate::Kernel
