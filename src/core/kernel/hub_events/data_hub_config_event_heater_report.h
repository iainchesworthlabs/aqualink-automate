#pragma once

#include <string>
#include <string_view>

#include <boost/uuid/uuid.hpp>
#include <nlohmann/json.hpp>

#include "kernel/auxillary_devices/heater_report.h"
#include "kernel/hub_events/data_hub_config_event.h"

namespace AqualinkAutomate::Kernel
{

	// Fired when what a heater unit reports changes: it starts or stops running, a fault
	// appears or clears, or the unit goes silent.
	class DataHub_ConfigEvent_HeaterReport : public DataHub_ConfigEvent
	{
	public:
		DataHub_ConfigEvent_HeaterReport(const boost::uuids::uuid& device_id, std::string_view label, HeaterReports reports);
		~DataHub_ConfigEvent_HeaterReport() override = default;

		nlohmann::json ToJSON() const override;

	private:
		boost::uuids::uuid m_DeviceId;
		std::string m_Label;
		HeaterReports m_Reports;
	};

}
// namespace AqualinkAutomate::Kernel
