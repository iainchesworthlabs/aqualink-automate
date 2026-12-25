#pragma once

#include <cstdint>
#include <map>
#include <string>
#include <vector>

#include <nlohmann/json.hpp>

namespace AqualinkAutomate::Energy
{

	// A period of the week that has its own price. A window whose end is not later than
	// its start runs past midnight and belongs to the day on which it STARTS (so a Friday
	// 22:00-06:00 window still applies at 05:00 on Saturday).
	struct TariffWindow
	{
		std::uint8_t days_of_week{ 0x7F };   // bitmask, bit0 = Monday .. bit6 = Sunday
		int start_minute{ 0 };               // minutes after local midnight, 0..1439
		int end_minute{ 0 };                 // minutes after local midnight, 0..1439 (exclusive)
		double rate{ 0.0 };                  // price per kWh

		// Whether the given local weekday (Monday = 0) and minute of the day fall inside.
		bool Contains(int weekday, int minute_of_day) const;

		bool operator==(const TariffWindow&) const = default;
	};

	// What the user tells the app about their equipment and electricity price. The panel
	// reports only on/off, so a device's energy is its run time multiplied by the wattage
	// entered here.
	struct EnergySettings
	{
		// ISO 4217 code ("AUD"). May be empty: see HasTariff().
		std::string currency;

		// Price per kWh when no window applies.
		double default_rate{ 0.0 };

		// The first window that contains the current time sets the price.
		std::vector<TariffWindow> windows;

		// Device key (see DeviceKey() in energy_service.h) -> rated power in watts.
		std::map<std::string, double, std::less<>> rated_watts;

		// Energy tracking does nothing until at least one device has a rated wattage.
		bool Enabled() const { return !rated_watts.empty(); }

		// A tariff is optional. Cost is worked out only when there is a currency and at
		// least one price; a price of zero counts only when it is given for a window.
		bool HasTariff() const { return !currency.empty() && (default_rate > 0.0 || !windows.empty()); }

		double RateAt(int weekday, int minute_of_day) const;

		bool operator==(const EnergySettings&) const = default;
	};

	nlohmann::json ToJson(const EnergySettings& settings);

	// Validate a (partial) document and apply it on top of `settings`. A field that is
	// present replaces the stored one completely; an absent field is left alone. When any
	// field is invalid nothing is applied, `error` describes the problem and `error_code`
	// carries the stable code that the web UI translates.
	bool ApplyJson(const nlohmann::json& json, EnergySettings& settings, std::string& error, std::string& error_code);

}
// namespace AqualinkAutomate::Energy
