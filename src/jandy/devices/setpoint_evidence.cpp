#include <cmath>

#include "devices/setpoint_evidence.h"

namespace AqualinkAutomate::Devices
{

	bool SetpointReported(const Kernel::DataHub& data_hub, Kernel::BodyOfWaterIds body, uint8_t expected, std::chrono::system_clock::time_point since)
	{
		const bool is_spa = (Kernel::BodyOfWaterIds::Spa == body);
		const auto setpoint = is_spa ? data_hub.SpaTempSetpoint() : data_hub.PoolTempSetpoint();
		const auto updated_at = is_spa ? data_hub.SpaTempSetpointUpdatedAt() : data_hub.PoolTempSetpointUpdatedAt();
		if (!setpoint.has_value() || !updated_at.has_value() || (updated_at.value() < since))
		{
			return false;
		}

		const double reported = (Kernel::TemperatureUnits::Celsius == data_hub.SystemTemperatureUnits())
			? setpoint->InCelsius().value()
			: setpoint->InFahrenheit().value();

		return std::lround(reported) == static_cast<long>(expected);
	}

}
// namespace AqualinkAutomate::Devices
