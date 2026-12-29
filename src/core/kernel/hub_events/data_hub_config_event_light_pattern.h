#pragma once

#include <optional>
#include <string>
#include <string_view>

#include <boost/uuid/uuid.hpp>
#include <nlohmann/json.hpp>

#include "kernel/auxillary_devices/light_pattern.h"
#include "kernel/hub_events/data_hub_config_event.h"

namespace AqualinkAutomate::Kernel
{

	// Fired when the pattern of a light changes, or is no longer known.
	class DataHub_ConfigEvent_LightPattern : public DataHub_ConfigEvent
	{
	public:
		DataHub_ConfigEvent_LightPattern(const boost::uuids::uuid& device_id, std::string_view label, std::optional<LightPatterns> pattern);
		~DataHub_ConfigEvent_LightPattern() override = default;

		nlohmann::json ToJSON() const override;

	private:
		boost::uuids::uuid m_DeviceId;
		std::string m_Label;
		std::optional<LightPatterns> m_Pattern;
	};

}
// namespace AqualinkAutomate::Kernel
