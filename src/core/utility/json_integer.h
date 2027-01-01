#pragma once

#include <concepts>
#include <cstdint>
#include <limits>
#include <optional>
#include <utility>

#include <nlohmann/json.hpp>

namespace AqualinkAutomate::Utility
{

	// The integer in the JSON value. Empty if it is not an integer, or is outside the limits.
	// nlohmann::json::get does not check the size: 4294967297 becomes 1 in a 32-bit integer.
	template<std::integral INTEGER>
	std::optional<INTEGER> IntegerInRange(const nlohmann::json& json, INTEGER minimum, INTEGER maximum = std::numeric_limits<INTEGER>::max())
	{
		const auto check = [&](auto value) -> std::optional<INTEGER>
		{
			const bool is_in_range = std::in_range<INTEGER>(value) && (static_cast<INTEGER>(value) >= minimum) && (static_cast<INTEGER>(value) <= maximum);
			return is_in_range ? std::optional{ static_cast<INTEGER>(value) } : std::nullopt;
		};

		if (json.is_number_unsigned())
		{
			return check(json.get<std::uint64_t>());
		}
		return json.is_number_integer() ? check(json.get<std::int64_t>()) : std::nullopt;
	}

}
// namespace AqualinkAutomate::Utility
