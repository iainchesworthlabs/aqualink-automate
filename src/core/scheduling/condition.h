#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include <nlohmann/json.hpp>

#include "kernel/temperature.h"

namespace AqualinkAutomate::Kernel { class DataHub; }

namespace AqualinkAutomate::Scheduling
{

	enum class Reading : std::uint8_t
	{
		AirTemp,    // air_temp
		PoolTemp,   // pool_temp
		SpaTemp,    // spa_temp
		Salt,       // salt      (ppm)
	};

	enum class Comparison : std::uint8_t
	{
		Above,      // above     strictly greater
		Below,      // below     strictly less
	};

	// A comparison of a live reading with a fixed value, e.g. "air temperature above 18 °C".
	struct Condition
	{
		Reading reading{ Reading::AirTemp };
		Comparison op{ Comparison::Above };
		double value{ 0.0 };
		Kernel::TemperatureUnits unit{ Kernel::TemperatureUnits::Celsius };   // ignored for salt

		friend bool operator==(const Condition&, const Condition&) = default;
	};

	inline constexpr std::size_t MAX_CONDITIONS{ 8 };

	// The current value in the condition's own unit. std::nullopt when there is no value
	// that can be trusted: never received, stale, or from a body of water that is not
	// circulating.
	std::optional<double> CurrentReading(const Condition& condition, const Kernel::DataHub& data_hub);

	// Does a reading satisfy the condition?
	bool IsMet(const Condition& condition, double reading);

	// Has a reading moved at least `margin` back past the value, on the side that does
	// not satisfy the condition?
	bool IsClearedBy(const Condition& condition, double reading, double margin);

	nlohmann::json ToJson(const Condition& condition);

	// Parse + validate. Returns std::nullopt and sets `error` on any invalid field.
	std::optional<Condition> ConditionFromJson(const nlohmann::json& json, std::string& error);

}
// namespace AqualinkAutomate::Scheduling
