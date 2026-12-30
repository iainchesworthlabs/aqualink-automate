#pragma once

#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <vector>

#include <nlohmann/json.hpp>

#include "kernel/chemistry_controller_settings.h"

namespace AqualinkAutomate::Kernel
{

	// The settings of a chemistry controller that a person can change from the app. The type of feeder,
	// the kind of chemical, the dates, the calibration and the manual feed stay at the panel.
	enum class ChemistrySettingIds : uint8_t
	{
		OrpSetpoint,
		OrpHighAlert,
		OrpLowAlert,
		OrpFeedTime,
		OrpDelay,
		OrpWaitForPh,
		OrpStopPh,
		PhSetpoint,
		PhHighAlert,
		PhLowAlert,
		PhFeedTime,
		PhDelay
	};

	// New values by setting: millivolts, tenths of a pH, minutes, milliseconds of feed time
	// (CONTINUOUS_FEED if it does not stop), and 0 or 1 for no or yes.
	using ChemistryControllerChange = std::map<ChemistrySettingIds, int>;
	inline constexpr int CONTINUOUS_FEED{ 0 };

	// The present value, or empty if the controller did not report it.
	std::optional<int> ValueOf(const ChemistryControllerSettings& settings, ChemistrySettingIds id);

	// All the values that the panel accepts, in the order of its menu.
	std::vector<int> PossibleValues(ChemistrySettingIds id);

	// Does the panel accept each value?
	bool IsPossible(const ChemistryControllerChange& change);

	// All the settings that the controller reported.
	ChemistryControllerChange PresentValues(const ChemistryControllerSettings& settings);

	// After the change, is each target between its two alert limits? The panel does not examine this.
	// Values that are not known do not count, and neither do targets and limits that the change leaves as
	// they are.
	bool KeepsTargetBetweenAlerts(const ChemistryControllerChange& present, const ChemistryControllerChange& change);

	// Does the controller report all the new values itself? A last known value is not a report.
	bool IsReported(const ChemistryControllerSettings& settings, const ChemistryControllerChange& change);

	// For the log and the list of commands.
	std::string Describe(const ChemistryControllerChange& change);

	// The possible values, with the field names of the "controller" object.
	nlohmann::json PossibleValuesToJson();

	// Reads {"orp":{"setpoint_mv":700},"ph":{"setpoint":7.6}}. Empty if a field is not known, has the wrong
	// type or is not in the steps of the panel, or if there is no field.
	std::optional<ChemistryControllerChange> ChemistryControllerChangeFromJson(const nlohmann::json& j);

}
// namespace AqualinkAutomate::Kernel
