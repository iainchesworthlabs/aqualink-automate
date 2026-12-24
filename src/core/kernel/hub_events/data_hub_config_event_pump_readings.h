#pragma once

#include <optional>
#include <string>
#include <string_view>

#include <boost/uuid/uuid.hpp>
#include <nlohmann/json.hpp>

#include "kernel/auxillary_devices/pump_readings.h"
#include "kernel/hub_events/data_hub_config_event.h"

namespace AqualinkAutomate::Kernel
{

	// Fired when a variable-speed pump's speed, power or flow changes, and with no readings
	// when the pump stops reporting. Separate from the button-state event, which the web UI
	// treats as confirmation that a command took effect.
	class DataHub_ConfigEvent_PumpReadings : public DataHub_ConfigEvent
	{
	public:
		DataHub_ConfigEvent_PumpReadings(const boost::uuids::uuid& device_id, std::string_view label, std::optional<PumpReadings> readings);
		~DataHub_ConfigEvent_PumpReadings() override = default;

		boost::uuids::uuid DeviceId() const;
		std::string_view Label() const;
		const std::optional<PumpReadings>& Readings() const;

		nlohmann::json ToJSON() const override;

	private:
		boost::uuids::uuid m_DeviceId;
		std::string m_Label;
		std::optional<PumpReadings> m_Readings;
	};

}
// namespace AqualinkAutomate::Kernel
