#pragma once

#include <chrono>
#include <ctime>

#include "platform/safe_ctime.h"

namespace AqualinkAutomate::Scheduling
{

	inline std::tm LocalTime(std::chrono::system_clock::time_point tp)
	{
		std::tm tm{};
		(void)Platform::SafeLocalTime(tm, std::chrono::system_clock::to_time_t(tp));
		return tm;
	}

	// The instant of a local wall-clock time. Out-of-range days and minutes carry
	// over, and a time skipped by a daylight-saving change moves past the gap.
	inline std::chrono::system_clock::time_point FromLocal(int year, int month, int day, int hour, int minute)
	{
		std::tm tm{};
		tm.tm_year = year - 1900;
		tm.tm_mon = month - 1;
		tm.tm_mday = day;
		tm.tm_hour = hour;
		tm.tm_min = minute;
		tm.tm_isdst = -1;   // let the C library decide
		return std::chrono::system_clock::from_time_t(std::mktime(&tm));
	}

}
// namespace AqualinkAutomate::Scheduling
