#pragma once

#include <chrono>
#include <cstdint>
#include <optional>

namespace AqualinkAutomate::Scheduling
{

	enum class SunEvent : std::uint8_t
	{
		Sunrise,
		Sunset,
	};

	struct GeoLocation
	{
		double latitude{ 0.0 };    // degrees, north positive (-90..90)
		double longitude{ 0.0 };   // degrees, east positive (-180..180)
	};

	// The instant of sunrise or sunset on a calendar day at a location, to within
	// about a minute (NOAA solar equations, standard refraction, sea-level horizon).
	// The calculation is local: no network service is involved.
	//
	// `solar_day` is the day at the location's own longitude, which is not always the
	// calendar date in the location's time zone; callers convert the returned instant
	// to local time to find its date.  Returns std::nullopt when the sun does not
	// cross the horizon that day (polar day or polar night).
	std::optional<std::chrono::sys_seconds> SunEventTime(std::chrono::sys_days solar_day, SunEvent event, const GeoLocation& location);

}
// namespace AqualinkAutomate::Scheduling
