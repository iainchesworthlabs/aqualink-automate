#pragma once

#include <cstdint>
#include <optional>
#include <string>

#include <boost/signals2.hpp>

#include "interfaces/ihub.h"

namespace AqualinkAutomate::Kernel
{

	// Live energy figures. Written only by Energy::EnergyService and read by the consumers
	// that publish them (MQTT / Home Assistant). Everything stays at its default, with
	// Enabled false, until at least one device has a rated wattage.
	class EnergyHub : public Interfaces::IHub
	{
	public:
		EnergyHub() = default;
		~EnergyHub() override = default;

	public:
		bool Enabled{ false };
		std::string Currency;           // ISO 4217, empty when there is no tariff and so no cost
		double EstimatedWatts{ 0.0 };   // rated power of the devices that are on now
		double TotalKwh{ 0.0 };         // sum of every recorded day
		double TotalCost{ 0.0 };

		// When the totals began at zero (unix seconds, UTC). Set only when they are kept in
		// memory and so begin again at each start of the app.
		std::optional<std::int64_t> ResetTime;

		// Fired when Enabled or Currency changes, because the set of published Home
		// Assistant entities depends on both.
		mutable boost::signals2::signal<void()> AvailabilityChangedSignal;
	};

}
// namespace AqualinkAutomate::Kernel
