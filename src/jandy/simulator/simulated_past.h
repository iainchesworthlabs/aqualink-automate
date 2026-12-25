#pragma once

#include <chrono>
#include <cstdint>
#include <string>

#include "energy/energy_settings.h"
#include "history/history_service.h"

namespace AqualinkAutomate::Simulator
{

	inline constexpr std::chrono::days SIMULATED_PAST{ 30 };

	/// Give the simulated pool a past, so that the trends and energy pages have data at once.
	/// The past is what a SimulatedPool does when it runs from `now` minus SIMULATED_PAST to
	/// `now` with the programs that it starts with, plus an evening in the spa each week.
	///
	/// `history` must have started.  Does nothing if it already has data.
	void AddSimulatedPast(History::HistoryService& history, std::int64_t now);

	/// The energy that the equipment used in the same past, in the daily totals of the energy
	/// service.  `database` is the history database, after the energy service has started.
	void AddSimulatedEnergyUse(const std::string& database, const Energy::EnergySettings& settings, std::int64_t now);

}
// namespace AqualinkAutomate::Simulator
