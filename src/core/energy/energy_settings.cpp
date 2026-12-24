#include <algorithm>
#include <cmath>
#include <format>
#include <optional>
#include <string_view>
#include <utility>

#include "energy/energy_settings.h"

namespace AqualinkAutomate::Energy
{
	namespace
	{
		constexpr int MINUTES_PER_DAY = 24 * 60;
		constexpr double MAX_RATED_WATTS = 50000.0;
		constexpr double MAX_RATE = 100000.0;
		constexpr std::size_t MAX_WINDOWS = 24;
		constexpr std::size_t MAX_DEVICES = 256;
		constexpr std::uint8_t ALL_DAYS = 0x7F;

		bool IsNumberInRange(const nlohmann::json& value, double low, double high)
		{
			return value.is_number() && std::isfinite(value.get<double>()) && value.get<double>() >= low && value.get<double>() <= high;
		}

		std::string FormatMinute(int minute_of_day)
		{
			return std::format("{:02}:{:02}", minute_of_day / 60, minute_of_day % 60);
		}

		// Strict "HH:MM" -> minutes after midnight.
		std::optional<int> ParseMinute(const nlohmann::json& value)
		{
			if (!value.is_string())
			{
				return std::nullopt;
			}

			const auto& text = value.get_ref<const std::string&>();
			const auto digit = [&text](std::size_t index) { return text[index] >= '0' && text[index] <= '9'; };
			if (text.size() != 5 || text[2] != ':' || !digit(0) || !digit(1) || !digit(3) || !digit(4))
			{
				return std::nullopt;
			}

			const int hour = ((text[0] - '0') * 10) + (text[1] - '0');
			const int minute = ((text[3] - '0') * 10) + (text[4] - '0');
			if (hour > 23 || minute > 59)
			{
				return std::nullopt;
			}
			return (hour * 60) + minute;
		}

		std::optional<TariffWindow> ParseWindow(const nlohmann::json& json)
		{
			if (!json.is_object() || !json.contains("start") || !json.contains("end") || !json.contains("rate"))
			{
				return std::nullopt;
			}

			TariffWindow window;

			const auto start = ParseMinute(json["start"]);
			const auto end = ParseMinute(json["end"]);
			if (!start.has_value() || !end.has_value() || !IsNumberInRange(json["rate"], 0.0, MAX_RATE))
			{
				return std::nullopt;
			}
			window.start_minute = start.value();
			window.end_minute = end.value();
			window.rate = json["rate"].get<double>();

			if (json.contains("days_of_week"))
			{
				const auto& days = json["days_of_week"];
				if (!days.is_number_integer() || days.get<std::int64_t>() < 1 || days.get<std::int64_t>() > ALL_DAYS)
				{
					return std::nullopt;
				}
				window.days_of_week = static_cast<std::uint8_t>(days.get<std::int64_t>());
			}

			return window;
		}

		bool Fail(std::string& error, std::string& error_code, std::string_view message, std::string_view code)
		{
			error = message;
			error_code = code;
			return false;
		}
	}
	// unnamed namespace

	bool TariffWindow::Contains(int weekday, int minute_of_day) const
	{
		const auto applies_on = [this](int day) { return (days_of_week & (1U << day)) != 0; };

		if (start_minute < end_minute)
		{
			return applies_on(weekday) && minute_of_day >= start_minute && minute_of_day < end_minute;
		}

		// Runs past midnight: the evening part belongs to today, the morning part to a
		// window that started yesterday.
		const int yesterday = (weekday + 6) % 7;
		return (applies_on(weekday) && minute_of_day >= start_minute)
			|| (applies_on(yesterday) && minute_of_day < end_minute);
	}

	double EnergySettings::RateAt(int weekday, int minute_of_day) const
	{
		const auto window = std::ranges::find_if(windows, [weekday, minute_of_day](const TariffWindow& candidate) { return candidate.Contains(weekday, minute_of_day); });
		return (window != windows.end()) ? window->rate : default_rate;
	}

	nlohmann::json ToJson(const EnergySettings& settings)
	{
		nlohmann::json windows = nlohmann::json::array();
		for (const auto& window : settings.windows)
		{
			windows.push_back({
				{ "days_of_week", window.days_of_week },
				{ "start", FormatMinute(window.start_minute) },
				{ "end", FormatMinute(window.end_minute) },
				{ "rate", window.rate },
			});
		}

		nlohmann::json rated_watts = nlohmann::json::object();
		for (const auto& [key, watts] : settings.rated_watts)
		{
			rated_watts[key] = watts;
		}

		return {
			{ "currency", settings.currency },
			{ "default_rate", settings.default_rate },
			{ "windows", std::move(windows) },
			{ "rated_watts", std::move(rated_watts) },
		};
	}

	bool ApplyJson(const nlohmann::json& json, EnergySettings& settings, std::string& error, std::string& error_code)
	{
		if (!json.is_object())
		{
			return Fail(error, error_code, "energy must be an object", "invalid_energy");
		}

		EnergySettings updated = settings;

		if (json.contains("currency"))
		{
			const auto& currency = json["currency"];
			const auto is_code = [](const std::string& text) { return text.size() == 3 && std::ranges::all_of(text, [](char c) { return c >= 'A' && c <= 'Z'; }); };
			if (!currency.is_string() || (!currency.get_ref<const std::string&>().empty() && !is_code(currency.get_ref<const std::string&>())))
			{
				return Fail(error, error_code, "energy.currency must be empty or a three-letter ISO 4217 code", "invalid_energy_currency");
			}
			updated.currency = currency.get<std::string>();
		}

		if (json.contains("default_rate"))
		{
			if (!IsNumberInRange(json["default_rate"], 0.0, MAX_RATE))
			{
				return Fail(error, error_code, "energy.default_rate must be zero or greater", "invalid_energy_rate");
			}
			updated.default_rate = json["default_rate"].get<double>();
		}

		if (json.contains("windows"))
		{
			if (!json["windows"].is_array() || json["windows"].size() > MAX_WINDOWS)
			{
				return Fail(error, error_code, "energy.windows must be an array of at most 24 entries", "invalid_energy_window");
			}
			updated.windows.clear();
			for (const auto& entry : json["windows"])
			{
				auto window = ParseWindow(entry);
				if (!window.has_value())
				{
					return Fail(error, error_code, "each energy.windows entry needs start and end as HH:MM, a rate of zero or greater, and an optional days_of_week mask of 1..127", "invalid_energy_window");
				}
				updated.windows.push_back(window.value());
			}
		}

		if (json.contains("rated_watts"))
		{
			if (!json["rated_watts"].is_object() || json["rated_watts"].size() > MAX_DEVICES)
			{
				return Fail(error, error_code, "energy.rated_watts must be an object of device to watts", "invalid_energy_watts");
			}
			updated.rated_watts.clear();
			for (const auto& [key, watts] : json["rated_watts"].items())
			{
				if (key.empty() || !IsNumberInRange(watts, 0.0, MAX_RATED_WATTS))
				{
					return Fail(error, error_code, "energy.rated_watts values must be 0..50000", "invalid_energy_watts");
				}

				// Zero means "do not track this device".
				if (watts.get<double>() > 0.0)
				{
					updated.rated_watts.try_emplace(key, watts.get<double>());
				}
			}
		}

		settings = std::move(updated);
		return true;
	}

}
// namespace AqualinkAutomate::Energy
