#include <string>

#include <magic_enum/magic_enum.hpp>

#include "kernel/auxillary_devices/auxillary_device.h"
#include "kernel/auxillary_devices/heater_report.h"
#include "kernel/auxillary_traits/auxillary_traits_types.h"

namespace AqualinkAutomate::Kernel
{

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
