#pragma once

#include <chrono>
#include <optional>
#include <string>

namespace AqualinkAutomate::Utility
{

	// Reads the date and time that a panel shows as text on its home page: "12/25/26 Fri" (month,
	// day, year from 2000) and "7:48 AM". Returns std::nullopt when one of them is not valid.
	std::optional<std::chrono::local_time<std::chrono::minutes>> ParsePanelDateTime(const std::string& date_text, const std::string& time_text);

}
// namespace AqualinkAutomate::Utility
