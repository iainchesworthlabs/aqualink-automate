#include "utility/panel_date_time.h"

#include <cctype>
#include <cstddef>
#include <string_view>

#include "utility/string_manipulation.h"
#include "utility/to_number.h"

namespace AqualinkAutomate::Utility
{

	namespace
	{
		// Takes the number at the start of the text, which must have one or two digits.
		std::optional<int> TakeNumber(std::string_view& text)
		{
			constexpr std::size_t MAX_DIGITS{ 2 };

			std::size_t digits = 0;
			while ((digits < text.size()) && (0 != std::isdigit(static_cast<unsigned char>(text[digits]))))
			{
				++digits;
			}

			if ((0 == digits) || (digits > MAX_DIGITS))
			{
				return std::nullopt;
			}

			const auto number = ToNumber<int>(std::string{ text.substr(0, digits) });
			text.remove_prefix(digits);
			return number;
		}

		bool TakeCharacter(std::string_view& text, char expected)
		{
			if (text.empty() || (text.front() != expected))
			{
				return false;
			}

			text.remove_prefix(1);
			return true;
		}

		std::optional<std::chrono::local_days> ParseDate(std::string_view text)
		{
			constexpr int CENTURY{ 2000 };

			const auto month = TakeNumber(text);
			if (!month.has_value() || !TakeCharacter(text, '/'))
			{
				return std::nullopt;
			}

			const auto day = TakeNumber(text);
			if (!day.has_value() || !TakeCharacter(text, '/'))
			{
				return std::nullopt;
			}

			const auto year = TakeNumber(text);
			if (!year.has_value())
			{
				return std::nullopt;
			}

			const std::chrono::year_month_day date{ std::chrono::year{ CENTURY + year.value() }, std::chrono::month{ static_cast<unsigned>(month.value()) }, std::chrono::day{ static_cast<unsigned>(day.value()) } };
			return date.ok() ? std::optional{ std::chrono::local_days{ date } } : std::nullopt;
		}

		std::optional<std::chrono::minutes> ParseTime(std::string_view text)
		{
			constexpr int NOON{ 12 };
			constexpr int MINUTES_PER_HOUR{ 60 };

			const auto hour = TakeNumber(text);
			if (!hour.has_value() || !TakeCharacter(text, ':'))
			{
				return std::nullopt;
			}

			const auto minute = TakeNumber(text);
			if (!minute.has_value() || (hour.value() < 1) || (hour.value() > NOON) || (minute.value() >= MINUTES_PER_HOUR))
			{
				return std::nullopt;
			}

			const std::string half = TrimWhitespace(std::string{ text });
			if ((half != "AM") && (half != "PM"))
			{
				return std::nullopt;
			}

			return std::chrono::hours{ (hour.value() % NOON) + ((half == "PM") ? NOON : 0) } + std::chrono::minutes{ minute.value() };
		}
	}
	// unnamed namespace

	std::optional<std::chrono::local_time<std::chrono::minutes>> ParsePanelDateTime(const std::string& date_text, const std::string& time_text)
	{
		const std::string date_line = TrimWhitespace(date_text);
		const std::string time_line = TrimWhitespace(time_text);

		const auto date = ParseDate(date_line);
		const auto time = ParseTime(time_line);
		if (!date.has_value() || !time.has_value())
		{
			return std::nullopt;
		}

		return date.value() + time.value();
	}

}
// namespace AqualinkAutomate::Utility
