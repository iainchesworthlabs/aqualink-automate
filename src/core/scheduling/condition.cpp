#include <array>
#include <cmath>
#include <format>
#include <string_view>
#include <utility>

#include "kernel/body_of_water_ids.h"
#include "kernel/data_hub.h"
#include "scheduling/condition.h"

namespace AqualinkAutomate::Scheduling
{
	namespace
	{
		constexpr std::array<std::pair<Reading, std::string_view>, 4> READING_NAMES
		{ {
			{ Reading::AirTemp, "air_temp" },
			{ Reading::PoolTemp, "pool_temp" },
			{ Reading::SpaTemp, "spa_temp" },
			{ Reading::Salt, "salt" },
		} };

		struct ValueRange { double low; double high; };

		constexpr ValueRange AllowedValues(Reading reading, Kernel::TemperatureUnits unit)
		{
			if (Reading::Salt == reading) { return { 0.0, 10000.0 }; }
			return (Kernel::TemperatureUnits::Celsius == unit) ? ValueRange{ -40.0, 60.0 } : ValueRange{ -40.0, 140.0 };
		}

		std::string JsonText(const nlohmann::json& json, const char* key)
		{
			return (json.contains(key) && json[key].is_string()) ? json[key].get<std::string>() : std::string{};
		}

		std::optional<double> InUnit(const std::optional<Kernel::Temperature>& temperature, bool is_stale, Kernel::TemperatureUnits unit)
		{
			if (!temperature.has_value() || is_stale)
			{
				return std::nullopt;
			}
			return (Kernel::TemperatureUnits::Celsius == unit) ? temperature->InCelsius().value() : temperature->InFahrenheit().value();
		}
	}
	// unnamed namespace

	std::optional<double> CurrentReading(const Condition& condition, const Kernel::DataHub& data_hub)
	{
		switch (condition.reading)
		{
		case Reading::AirTemp:
			return InUnit(data_hub.AirTemp(), data_hub.AirTempIsStale(), condition.unit);

		case Reading::PoolTemp:
			return InUnit(data_hub.CurrentTempForReporting(Kernel::BodyOfWaterIds::Pool), data_hub.PoolTempIsStale(), condition.unit);

		case Reading::SpaTemp:
			return InUnit(data_hub.CurrentTempForReporting(Kernel::BodyOfWaterIds::Spa), data_hub.SpaTempIsStale(), condition.unit);

		case Reading::Salt:
			// The hub holds 0 until a chlorinator reports a level.
			if (const auto salt = static_cast<double>(data_hub.SaltLevel().value()); salt > 0.0) { return salt; }
			break;
		}

		return std::nullopt;
	}

	bool IsMet(const Condition& condition, double reading)
	{
		return (Comparison::Above == condition.op) ? reading > condition.value : reading < condition.value;
	}

	bool IsClearedBy(const Condition& condition, double reading, double margin)
	{
		return (Comparison::Above == condition.op) ? reading <= condition.value - margin : reading >= condition.value + margin;
	}

	nlohmann::json ToJson(const Condition& condition)
	{
		std::string_view reading_name;
		for (const auto& [reading, name] : READING_NAMES)
		{
			if (reading == condition.reading) { reading_name = name; }
		}

		nlohmann::json json{
			{ "reading", std::string{ reading_name } },
			{ "op", (Comparison::Above == condition.op) ? "above" : "below" },
			{ "value", condition.value },
		};
		if (Reading::Salt == condition.reading)
		{
			json["unit"] = "ppm";
		}
		else
		{
			json["unit"] = (Kernel::TemperatureUnits::Celsius == condition.unit) ? "C" : "F";
		}
		return json;
	}

	std::optional<Condition> ConditionFromJson(const nlohmann::json& json, std::string& error)
	{
		if (!json.is_object())
		{
			error = "a condition must be a JSON object";
			return std::nullopt;
		}

		Condition condition;

		const auto reading_text = JsonText(json, "reading");
		bool known_reading = false;
		for (const auto& [reading, name] : READING_NAMES)
		{
			if (name == reading_text)
			{
				condition.reading = reading;
				known_reading = true;
			}
		}
		if (!known_reading)
		{
			error = "reading must be \"air_temp\", \"pool_temp\", \"spa_temp\" or \"salt\"";
			return std::nullopt;
		}

		const auto op = JsonText(json, "op");
		if (op != "above" && op != "below")
		{
			error = "op must be \"above\" or \"below\"";
			return std::nullopt;
		}
		condition.op = (op == "above") ? Comparison::Above : Comparison::Below;

		// The unit is never assumed: 30 means very different things in C and F.
		const auto unit = JsonText(json, "unit");
		if (Reading::Salt == condition.reading)
		{
			if (unit != "ppm")
			{
				error = "unit must be \"ppm\" for salt";
				return std::nullopt;
			}
		}
		else if (unit == "C" || unit == "F")
		{
			condition.unit = (unit == "C") ? Kernel::TemperatureUnits::Celsius : Kernel::TemperatureUnits::Fahrenheit;
		}
		else
		{
			error = "unit must be \"C\" or \"F\" for a temperature";
			return std::nullopt;
		}

		if (!json.contains("value") || !json["value"].is_number())
		{
			error = "value (number) is required";
			return std::nullopt;
		}
		condition.value = json["value"].get<double>();

		const auto [low, high] = AllowedValues(condition.reading, condition.unit);
		if (!std::isfinite(condition.value) || condition.value < low || condition.value > high)
		{
			error = std::format("value must be from {} to {}", low, high);
			return std::nullopt;
		}

		return condition;
	}

}
// namespace AqualinkAutomate::Scheduling
