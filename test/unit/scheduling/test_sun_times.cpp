#include <chrono>
#include <cstdlib>
#include <string>

#include <boost/test/unit_test.hpp>

#include "scheduling/sun_times.h"

using namespace AqualinkAutomate::Scheduling;
using namespace std::chrono;

BOOST_AUTO_TEST_SUITE(TestSuite_SunTimes)

// Reference instants from the independent Python package "astral" (UTC).
BOOST_AUTO_TEST_CASE(Matches_ReferenceTimes_WithinTwoMinutes)
{
	struct Reference
	{
		std::string name;
		GeoLocation location;
		sys_days day;
		SunEvent event;
		sys_seconds expected;
	};

	constexpr GeoLocation melbourne{ -37.8136, 144.9631 };
	constexpr GeoLocation greenwich{ 51.4769, 0.0 };
	constexpr GeoLocation phoenix{ 33.4484, -112.074 };

	const Reference references[]
	{
		{ "Melbourne summer sunrise", melbourne, 2026y / 12 / 24, SunEvent::Sunrise, sys_days{ 2026y / 12 / 23 } + 18h + 56min + 8s },
		{ "Melbourne summer sunset", melbourne, 2026y / 12 / 24, SunEvent::Sunset, sys_days{ 2026y / 12 / 24 } + 9h + 42min + 51s },
		{ "Melbourne winter sunrise", melbourne, 2026y / 6 / 21, SunEvent::Sunrise, sys_days{ 2026y / 6 / 20 } + 21h + 35min + 52s },
		{ "Melbourne winter sunset", melbourne, 2026y / 6 / 21, SunEvent::Sunset, sys_days{ 2026y / 6 / 21 } + 7h + 7min + 54s },
		{ "Greenwich equinox sunrise", greenwich, 2026y / 3 / 20, SunEvent::Sunrise, sys_days{ 2026y / 3 / 20 } + 6h + 3min + 9s },
		{ "Greenwich solstice sunset", greenwich, 2026y / 6 / 21, SunEvent::Sunset, sys_days{ 2026y / 6 / 21 } + 20h + 20min + 31s },
		{ "Phoenix sunrise", phoenix, 2026y / 6 / 21, SunEvent::Sunrise, sys_days{ 2026y / 6 / 21 } + 12h + 19min + 14s },
	};

	for (const auto& reference : references)
	{
		BOOST_TEST_CONTEXT(reference.name)
		{
			const auto actual = SunEventTime(reference.day, reference.event, reference.location);
			BOOST_REQUIRE(actual.has_value());
			BOOST_CHECK_LE(std::abs((*actual - reference.expected).count()), 120);
		}
	}
}

BOOST_AUTO_TEST_CASE(PolarDayAndNight_HaveNoEvent)
{
	constexpr GeoLocation tromso{ 69.65, 18.96 };
	for (const auto event : { SunEvent::Sunrise, SunEvent::Sunset })
	{
		BOOST_CHECK(!SunEventTime(2026y / 6 / 21, event, tromso).has_value());
		BOOST_CHECK(!SunEventTime(2026y / 12 / 21, event, tromso).has_value());
		BOOST_CHECK(SunEventTime(2026y / 3 / 20, event, tromso).has_value());
		BOOST_CHECK(!SunEventTime(2026y / 6 / 21, event, GeoLocation{ 90.0, 0.0 }).has_value());
	}
}

BOOST_AUTO_TEST_SUITE_END()
