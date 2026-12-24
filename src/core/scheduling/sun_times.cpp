#include <cmath>
#include <numbers>

#include "scheduling/sun_times.h"

namespace AqualinkAutomate::Scheduling
{
	namespace
	{
		// Centre of the sun 0.833 degrees below the horizon: refraction plus its radius.
		constexpr double SUNRISE_ZENITH_DEGREES{ 90.833 };
		constexpr double MINUTES_PER_DEGREE{ 4.0 };
		constexpr double NOON_MINUTES{ 720.0 };

		constexpr double ToRadians(double degrees) { return degrees * std::numbers::pi / 180.0; }
		constexpr double ToDegrees(double radians) { return radians * 180.0 / std::numbers::pi; }

		struct SolarPosition
		{
			double equation_of_time_minutes;
			double declination_radians;
		};

		// NOAA "Solar Calculator" equations (after Meeus, Astronomical Algorithms).
		SolarPosition SolarPositionAt(double unix_seconds)
		{
			const double julian_day = (unix_seconds / 86400.0) + 2440587.5;
			const double t = (julian_day - 2451545.0) / 36525.0;   // Julian centuries since J2000

			const double mean_longitude = ToRadians(std::fmod(280.46646 + (t * (36000.76983 + (t * 0.0003032))), 360.0));
			const double mean_anomaly = ToRadians(357.52911 + (t * (35999.05029 - (0.0001537 * t))));
			const double eccentricity = 0.016708634 - (t * (0.000042037 + (0.0000001267 * t)));

			const double equation_of_centre =
				(std::sin(mean_anomaly) * (1.914602 - (t * (0.004817 + (0.000014 * t)))))
				+ (std::sin(2.0 * mean_anomaly) * (0.019993 - (0.000101 * t)))
				+ (std::sin(3.0 * mean_anomaly) * 0.000289);

			const double ascending_node = ToRadians(125.04 - (1934.136 * t));
			const double apparent_longitude = ToRadians(ToDegrees(mean_longitude) + equation_of_centre - 0.00569 - (0.00478 * std::sin(ascending_node)));

			const double mean_obliquity = 23.0 + ((26.0 + ((21.448 - (t * (46.815 + (t * (0.00059 - (t * 0.001813)))))) / 60.0)) / 60.0);
			const double obliquity = ToRadians(mean_obliquity + (0.00256 * std::cos(ascending_node)));

			const double y = std::pow(std::tan(obliquity / 2.0), 2);
			const double equation_of_time = MINUTES_PER_DEGREE * ToDegrees(
				(y * std::sin(2.0 * mean_longitude))
				- (2.0 * eccentricity * std::sin(mean_anomaly))
				+ (4.0 * eccentricity * y * std::sin(mean_anomaly) * std::cos(2.0 * mean_longitude))
				- (0.5 * y * y * std::sin(4.0 * mean_longitude))
				- (1.25 * eccentricity * eccentricity * std::sin(2.0 * mean_anomaly)));

			return SolarPosition{
				.equation_of_time_minutes = equation_of_time,
				.declination_radians = std::asin(std::sin(obliquity) * std::sin(apparent_longitude)),
			};
		}
	}
	// unnamed namespace

	std::optional<std::chrono::sys_seconds> SunEventTime(std::chrono::sys_days solar_day, SunEvent event, const GeoLocation& location)
	{
		const auto midnight = static_cast<double>(std::chrono::sys_seconds{ solar_day }.time_since_epoch().count());
		const double latitude = ToRadians(location.latitude);

		// Start from local solar noon, then refine: the sun's position is needed at
		// the event itself, which is what is being solved for. Two passes settle it.
		double minutes = NOON_MINUTES - (MINUTES_PER_DEGREE * location.longitude);
		for (int pass = 0; pass < 3; ++pass)
		{
			const auto sun = SolarPositionAt(midnight + (minutes * 60.0));

			const double cos_hour_angle =
				(std::cos(ToRadians(SUNRISE_ZENITH_DEGREES)) / (std::cos(latitude) * std::cos(sun.declination_radians)))
				- (std::tan(latitude) * std::tan(sun.declination_radians));

			// Written so that a NaN (exactly at a pole) also reads as "no event".
			if (!(cos_hour_angle >= -1.0 && cos_hour_angle <= 1.0))
			{
				return std::nullopt;
			}

			const double hour_angle = ToDegrees(std::acos(cos_hour_angle));
			const double from_noon = (SunEvent::Sunrise == event) ? -hour_angle : hour_angle;
			minutes = NOON_MINUTES - (MINUTES_PER_DEGREE * (location.longitude - from_noon)) - sun.equation_of_time_minutes;
		}

		return std::chrono::sys_seconds{ std::chrono::seconds{ std::llround(midnight + (minutes * 60.0)) } };
	}

}
// namespace AqualinkAutomate::Scheduling
