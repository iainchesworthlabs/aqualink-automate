#pragma once

#include <string>

#include <boost/signals2.hpp>

#include "interfaces/ihub.h"

namespace AqualinkAutomate::Kernel
{

	// Live energy figures. Written only by Energy::EnergyService and read by the consumers
	// that publish them (MQTT / Home Assistant). Everything stays at its default, with
	// Enabled false, until history is on and at least one device has a rated wattage.
	class EnergyHub : public Interfaces::IHub
	{
	public:
		EnergyHub() = default;
		~EnergyHub() override = default;

	public:
		bool Enabled{ false };
		std::string Currency;           // ISO 4217, empty when there is no tariff and so no cost
		double EstimatedWatts{ 0.0 };   // rated power of the devices that are on now
		double TotalKwh{ 0.0 };         // sum of every stored day
		double TotalCost{ 0.0 };

		// Fired when Enabled or Currency changes, because the set of published Home
		// Assistant entities depends on both.
		mutable boost::signals2::signal<void()> AvailabilityChangedSignal;
	};

}
// namespace AqualinkAutomate::Kernel
