#include <string>

#include <magic_enum/magic_enum.hpp>

#include "kernel/auxillary_devices/auxillary_device.h"
#include "kernel/auxillary_devices/heater_report.h"
#include "kernel/auxillary_traits/auxillary_traits_types.h"

namespace AqualinkAutomate::Kernel
{

	std::string_view HeaterFaultName(HeaterFaults fault)
	{
		switch (fault)
		{
		case HeaterFaults::PressureSwitch:          return "Pressure switch";
		case HeaterFaults::HighLimit:               return "High limit";
		case HeaterFaults::ExternalSwitch1:         return "External switch 1";
		case HeaterFaults::ExternalSwitch2:         return "External switch 2";
		case HeaterFaults::AirFlowSwitch:           return "Air flow switch";
		case HeaterFaults::GasSwitch:               return "Gas switch";
		case HeaterFaults::FieldInterlock:          return "Field interlock";
		case HeaterFaults::TemperatureSensor:       return "Temperature sensor";
		case HeaterFaults::WaterSensorShorted:      return "Water sensor shorted";
		case HeaterFaults::WaterSensorOpen:         return "Water sensor open";
		case HeaterFaults::WaterTooHot:             return "Water too hot";
		case HeaterFaults::AirSensorShorted:        return "Air sensor shorted";
		case HeaterFaults::CoilSensorShorted:       return "Coil sensor shorted";
		case HeaterFaults::CoilSensorOpen:          return "Coil sensor open";
		case HeaterFaults::LowRefrigerantPressure:  return "Low refrigerant pressure";
		case HeaterFaults::HighRefrigerantPressure: return "High refrigerant pressure";
		case HeaterFaults::Offline:                 return "Offline";
		default:                                    return "Unknown fault";
		}
	}

	void WriteHeaterReports(nlohmann::json& j, const HeaterReports& reports)
	{
		std::optional<HeaterReport> combined;

		for (const auto& [address, report] : reports)
		{
			if (report.has_value())
			{
				if (!combined.has_value())
				{
					combined.emplace();
				}

				combined->IsRunning = combined->IsRunning || report->IsRunning;
				combined->IsCooling = combined->IsCooling || report->IsCooling;
				combined->Faults.insert(report->Faults.cbegin(), report->Faults.cend());
			}
		}

		j["heater_running"] = nullptr;
		j["heater_cooling"] = nullptr;
		j["heater_faults"] = nullptr;

		if (combined.has_value())
		{
			auto faults = nlohmann::json::array();
			for (const auto fault : combined->Faults)
			{
				faults.push_back(std::string{ magic_enum::enum_name(fault) });
			}

			j["heater_running"] = combined->IsRunning;
			j["heater_cooling"] = combined->IsCooling;
			j["heater_faults"] = std::move(faults);
		}
	}

	void WriteHeaterReports(nlohmann::json& j, const AuxillaryDevice& device)
	{
		if (const auto reports = device.AuxillaryTraits.TryGet(AuxillaryTraitsTypes::HeaterReportsTrait{}); reports.has_value())
		{
			WriteHeaterReports(j, reports.value());
		}
	}

}
// namespace AqualinkAutomate::Kernel
