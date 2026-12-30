#pragma once

#include <string>
#include <string_view>

#include <boost/uuid/uuid.hpp>
#include <nlohmann/json.hpp>

#include "kernel/auxillary_devices/light_description.h"
#include "kernel/hub_events/data_hub_config_event.h"

namespace AqualinkAutomate::Kernel
{

	// Fired when the brightness or the pattern of a light changes, or is no longer known.
	class DataHub_ConfigEvent_Light : public DataHub_ConfigEvent
	{
	public:
		DataHub_ConfigEvent_Light(const boost::uuids::uuid& device_id, std::string_view label, const LightDescription& light);
		~DataHub_ConfigEvent_Light() override = default;

		nlohmann::json ToJSON() const override;

	private:
		boost::uuids::uuid m_DeviceId;
		std::string m_Label;
		LightDescription m_Light;
	};

}
// namespace AqualinkAutomate::Kernel
