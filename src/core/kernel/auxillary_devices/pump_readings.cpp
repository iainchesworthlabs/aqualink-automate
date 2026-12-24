#include "kernel/auxillary_devices/auxillary_device.h"
#include "kernel/auxillary_devices/pump_readings.h"
#include "kernel/auxillary_traits/auxillary_traits_types.h"
#include "utility/json_serialization_helpers.h"

namespace AqualinkAutomate::Kernel
{

	namespace
	{
		// FlowRate stores litres per minute, so a whole-GPM reading does not convert back
		// exactly. One decimal place is finer than any supported pump reports.
		std::optional<double> FlowInRoundedGPM(const std::optional<FlowRate>& flow)
		{
			if (!flow.has_value())
			{
				return std::nullopt;
			}

			return Utility::RoundToDecimalPlaces(flow->InGPM().value(), 1);
		}

		template<typename VALUE>
		nlohmann::json ValueOrNull(const std::optional<VALUE>& value)
		{
			return value.has_value() ? nlohmann::json(value.value()) : nlohmann::json(nullptr);
		}
	}
	// unnamed namespace

	bool PumpReadings::HasSameValues(const PumpReadings& other) const
	{
		return RPM == other.RPM
			&& PowerWatts == other.PowerWatts
			&& FlowInRoundedGPM(Flow) == FlowInRoundedGPM(other.Flow);
	}

	bool IsVariableSpeedPump(const AuxillaryDevice& device)
	{
		const auto speed = device.AuxillaryTraits.TryGet(AuxillaryTraitsTypes::PumpSpeedTrait{});
		return speed.has_value() && PumpSpeeds::VariableSpeed == speed.value();
	}

	void WritePumpReadings(nlohmann::json& j, const std::optional<PumpReadings>& readings)
	{
		j["rpm"] = nullptr;
		j["power_watts"] = nullptr;
		j["flow_gpm"] = nullptr;
		j["readings_last_updated"] = nullptr;

		if (readings.has_value())
		{
			j["rpm"] = ValueOrNull(readings->RPM);
			j["power_watts"] = ValueOrNull(readings->PowerWatts);
			j["flow_gpm"] = ValueOrNull(FlowInRoundedGPM(readings->Flow));
			j["readings_last_updated"] = std::chrono::duration_cast<std::chrono::seconds>(readings->UpdatedAt.time_since_epoch()).count();
		}
	}

	void WritePumpReadings(nlohmann::json& j, const AuxillaryDevice& device)
	{
		if (IsVariableSpeedPump(device))
		{
			WritePumpReadings(j, device.AuxillaryTraits.TryGet(AuxillaryTraitsTypes::PumpReadingsTrait{}));
		}
	}

}
// namespace AqualinkAutomate::Kernel
