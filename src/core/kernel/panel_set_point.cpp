#include "kernel/panel_set_point.h"

#include <algorithm>
#include <cmath>

#include "kernel/data_hub.h"

namespace AqualinkAutomate::Kernel
{

	namespace
	{
		// The ends where the menus of the panel stop.
		constexpr PanelSetPointRange FREEZE_FAHRENHEIT{ .lowest = 34, .highest = 42 };
		constexpr PanelSetPointRange FREEZE_CELSIUS{ .lowest = 1, .highest = 5 };
		constexpr std::uint8_t LOWEST_POOL_FAHRENHEIT{ 34 };
		constexpr std::uint8_t LOWEST_POOL_CELSIUS{ 1 };
	}
	// unnamed namespace

	std::optional<PanelSetPointRange> RangeOf(PanelSetPoint set_point, const DataHub& data_hub)
	{
		if (!data_hub.IsSystemTemperatureUnitKnown())
		{
			return std::nullopt;
		}
		const bool is_celsius = (TemperatureUnits::Celsius == data_hub.SystemTemperatureUnits());

		if (PanelSetPoint::FreezeProtection == set_point)
		{
			return is_celsius ? FREEZE_CELSIUS : FREEZE_FAHRENHEIT;
		}

		const auto first = data_hub.PoolTempSetpoint();
		if ((PoolConfigurations::SingleBody != data_hub.PoolConfiguration) || !first.has_value())
		{
			return std::nullopt;
		}

		const auto lowest = is_celsius ? LOWEST_POOL_CELSIUS : LOWEST_POOL_FAHRENHEIT;
		const auto above = ToPanelDegrees(data_hub, first.value());
		return (above > lowest) ? std::optional{ PanelSetPointRange{ .lowest = lowest, .highest = static_cast<std::uint8_t>(above - 1) } } : std::nullopt;
	}

	Temperature FromPanelDegrees(const DataHub& data_hub, std::uint8_t degrees)
	{
		return (TemperatureUnits::Celsius == data_hub.SystemTemperatureUnits())
			? Temperature::ConvertToTemperatureInCelsius(degrees)
			: Temperature::ConvertToTemperatureInFahrenheit(degrees);
	}

	std::uint8_t ToPanelDegrees(const DataHub& data_hub, const Temperature& temperature)
	{
		constexpr double MAXIMUM{ 255.0 };
		const double degrees = (TemperatureUnits::Celsius == data_hub.SystemTemperatureUnits())
			? temperature.InCelsius().value()
			: temperature.InFahrenheit().value();
		return static_cast<std::uint8_t>(std::clamp(std::round(degrees), 0.0, MAXIMUM));
	}

}
// namespace AqualinkAutomate::Kernel
