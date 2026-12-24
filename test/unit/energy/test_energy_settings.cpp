#include <string>

#include <boost/test/unit_test.hpp>

#include <nlohmann/json.hpp>

#include "energy/energy_settings.h"

using namespace AqualinkAutomate;

namespace
{
	constexpr int MONDAY = 0;
	constexpr int FRIDAY = 4;
	constexpr int SATURDAY = 5;

	constexpr int At(int hour, int minute = 0) { return (hour * 60) + minute; }

	Energy::EnergySettings Apply(const nlohmann::json& json)
	{
		Energy::EnergySettings settings;
		std::string error;
		std::string error_code;
		BOOST_REQUIRE_MESSAGE(Energy::ApplyJson(json, settings, error, error_code), error);
		return settings;
	}
}

BOOST_AUTO_TEST_SUITE(TestSuite_EnergySettings)

BOOST_AUTO_TEST_CASE(RateAt_UsesFirstMatchingWindowThenTheDefault)
{
	const auto settings = Apply({
		{ "default_rate", 0.30 },
		{ "windows", {
			{ { "start", "15:00" }, { "end", "21:00" }, { "rate", 0.50 }, { "days_of_week", 0x1F } },
			{ { "start", "10:00" }, { "end", "16:00" }, { "rate", 0.10 } } } } });

	BOOST_CHECK_EQUAL(settings.RateAt(MONDAY, At(9, 59)), 0.30);
	BOOST_CHECK_EQUAL(settings.RateAt(MONDAY, At(10)), 0.10);
	BOOST_CHECK_EQUAL(settings.RateAt(MONDAY, At(15)), 0.50);     // both match: the first wins
	BOOST_CHECK_EQUAL(settings.RateAt(MONDAY, At(20, 59)), 0.50);
	BOOST_CHECK_EQUAL(settings.RateAt(MONDAY, At(21)), 0.30);     // the end is exclusive
	BOOST_CHECK_EQUAL(settings.RateAt(SATURDAY, At(15)), 0.10);   // the weekday window does not apply
}

BOOST_AUTO_TEST_CASE(RateAt_OvernightWindowBelongsToTheDayItStarts)
{
	const auto settings = Apply({
		{ "default_rate", 0.30 },
		{ "windows", { { { "start", "22:00" }, { "end", "06:00" }, { "rate", 0.10 }, { "days_of_week", 1 << FRIDAY } } } } });

	BOOST_CHECK_EQUAL(settings.RateAt(FRIDAY, At(5)), 0.30);
	BOOST_CHECK_EQUAL(settings.RateAt(FRIDAY, At(22)), 0.10);
	BOOST_CHECK_EQUAL(settings.RateAt(SATURDAY, At(5, 59)), 0.10);
	BOOST_CHECK_EQUAL(settings.RateAt(SATURDAY, At(6)), 0.30);
	BOOST_CHECK_EQUAL(settings.RateAt(SATURDAY, At(22)), 0.30);
}

BOOST_AUTO_TEST_CASE(RateAt_OvernightWindowWrapsFromSundayToMonday)
{
	const auto settings = Apply({ { "windows", { { { "start", "22:00" }, { "end", "06:00" }, { "rate", 0.10 }, { "days_of_week", 1 << 6 } } } } });

	BOOST_CHECK_EQUAL(settings.RateAt(MONDAY, At(5)), 0.10);
}

BOOST_AUTO_TEST_CASE(EqualStartAndEndIsAWholeDay)
{
	const auto settings = Apply({ { "windows", { { { "start", "00:00" }, { "end", "00:00" }, { "rate", 0.10 }, { "days_of_week", 1 << SATURDAY } } } } });

	BOOST_CHECK_EQUAL(settings.RateAt(SATURDAY, At(0)), 0.10);
	BOOST_CHECK_EQUAL(settings.RateAt(SATURDAY, At(23, 59)), 0.10);
	BOOST_CHECK_EQUAL(settings.RateAt(FRIDAY, At(12)), 0.0);
}

BOOST_AUTO_TEST_CASE(Json_RoundTrips)
{
	const auto settings = Apply({
		{ "currency", "AUD" },
		{ "default_rate", 0.30 },
		{ "windows", { { { "start", "22:05" }, { "end", "06:00" }, { "rate", 0.10 }, { "days_of_week", 3 } } } },
		{ "rated_watts", { { "Filter Pump", 1100 }, { "Aux3", 750.5 } } } });

	BOOST_CHECK(settings.Enabled());
	BOOST_CHECK(Apply(Energy::ToJson(settings)) == settings);
}

BOOST_AUTO_TEST_CASE(PartialUpdateKeepsOtherFieldsAndZeroWattsRemovesADevice)
{
	auto settings = Apply({ { "currency", "AUD" }, { "rated_watts", { { "Filter Pump", 1100 } } } });
	std::string error;
	std::string error_code;

	BOOST_REQUIRE(Energy::ApplyJson({ { "default_rate", 0.25 } }, settings, error, error_code));
	BOOST_CHECK_EQUAL(settings.currency, "AUD");
	BOOST_CHECK_EQUAL(settings.rated_watts.at("Filter Pump"), 1100);

	BOOST_REQUIRE(Energy::ApplyJson({ { "rated_watts", { { "Filter Pump", 0 } } } }, settings, error, error_code));
	BOOST_CHECK(!settings.Enabled());
	BOOST_CHECK_EQUAL(settings.default_rate, 0.25);
}

BOOST_AUTO_TEST_CASE(InvalidFieldsAreRejectedWithoutChangingAnything)
{
	const auto before = Apply({ { "currency", "AUD" }, { "default_rate", 0.30 }, { "rated_watts", { { "Filter Pump", 1100 } } } });
	const auto window = [](nlohmann::json overrides)
	{
		nlohmann::json entry = { { "start", "10:00" }, { "end", "12:00" }, { "rate", 0.1 } };
		entry.update(overrides);
		return nlohmann::json{ { "currency", "USD" }, { "windows", nlohmann::json::array({ entry }) } };
	};

	const std::pair<nlohmann::json, std::string> cases[] = {
		{ nlohmann::json::array(), "invalid_energy" },
		{ { { "currency", "aud" } }, "invalid_energy_currency" },
		{ { { "currency", 36 } }, "invalid_energy_currency" },
		{ { { "default_rate", -0.1 } }, "invalid_energy_rate" },
		{ { { "default_rate", "0.3" } }, "invalid_energy_rate" },
		{ { { "windows", "none" } }, "invalid_energy_window" },
		{ { { "windows", nlohmann::json::array({ 1 }) } }, "invalid_energy_window" },
		{ window({ { "start", "24:00" } }), "invalid_energy_window" },
		{ window({ { "start", "9:00" } }), "invalid_energy_window" },
		{ window({ { "end", "10:60" } }), "invalid_energy_window" },
		{ window({ { "end", 600 } }), "invalid_energy_window" },
		{ window({ { "rate", -1 } }), "invalid_energy_window" },
		{ window({ { "days_of_week", 0 } }), "invalid_energy_window" },
		{ window({ { "days_of_week", 128 } }), "invalid_energy_window" },
		{ { { "rated_watts", 5 } }, "invalid_energy_watts" },
		{ { { "rated_watts", { { "Filter Pump", -5 } } } }, "invalid_energy_watts" },
		{ { { "rated_watts", { { "Filter Pump", "1100" } } } }, "invalid_energy_watts" },
	};

	for (const auto& [json, expected_code] : cases)
	{
		auto settings = before;
		std::string error;
		std::string error_code;
		BOOST_CHECK_MESSAGE(!Energy::ApplyJson(json, settings, error, error_code), json.dump());
		BOOST_CHECK_EQUAL(error_code, expected_code);
		BOOST_CHECK(!error.empty());
		BOOST_CHECK(settings == before);
	}
}

BOOST_AUTO_TEST_SUITE_END()
