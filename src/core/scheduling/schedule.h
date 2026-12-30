#pragma once

#include <chrono>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include <boost/uuid/uuid.hpp>
#include <nlohmann/json.hpp>

#include "kernel/body_of_water_ids.h"
#include "scheduling/condition.h"
#include "scheduling/sun_times.h"

namespace AqualinkAutomate::Scheduling
{

	// Schedule actions mirror ICommandDispatcher capabilities exactly — no new
	// command types are invented. Wire names are snake_case.
	enum class ActionType : std::uint8_t
	{
		ButtonOn,               // button_on                (target = device label)
		ButtonOff,              // button_off               (target = device label)
		ButtonToggle,           // button_toggle            (target = device label)
		PoolSetpoint,           // pool_setpoint            (value 1..104)
		SpaSetpoint,            // spa_setpoint             (value 1..104)
		ChlorinatorPercent,     // chlorinator_percent      (value 0..100, pool)
		SpaChlorinatorPercent,  // spa_chlorinator_percent  (value 0..100)
		ChlorinatorBoostOn,     // chlorinator_boost_on
		ChlorinatorBoostOff,    // chlorinator_boost_off
		HeaterOn,               // heater_on                (target = "pool", "spa" or "solar")
		HeaterOff,              // heater_off               (target = "pool", "spa" or "solar")
		CirculationMode,        // circulation_mode         (target = mode string)
	};

	std::string_view ActionTypeToString(ActionType type);
	std::optional<ActionType> ActionTypeFromString(std::string_view text);

	// Does the action switch one device on or off?
	constexpr bool IsButtonAction(ActionType type)
	{
		return (ActionType::ButtonOn == type) || (ActionType::ButtonOff == type) || (ActionType::ButtonToggle == type);
	}

	struct Action
	{
		ActionType type{ ActionType::ButtonToggle };
		std::string target;   // device label (button_*, for people), heater, or circulation mode string
		int value{ 0 };       // setpoint / chlorinator percentage
		std::optional<boost::uuids::uuid> target_id{};   // the device of a button_* action; an older schedule has only the label
	};

	// Do two actions command the same piece of equipment (same device label, or the
	// same setpoint / chlorinator / circulation control)?
	bool ControlsSameEquipment(const Action& lhs, const Action& rhs);

	// The heater a heater action's target names; std::nullopt for any other text.
	std::optional<Kernel::BodyOfWaterIds> HeaterFromTarget(std::string_view target);

	// What makes a schedule come due.
	enum class TriggerType : std::uint8_t
	{
		Weekly,   // weekly   days_of_week at hour:minute
		Once,     // once     date at hour:minute; the schedule is disabled when it runs
		Sun,      // sun      days_of_week at sunrise/sunset plus sun_offset_minutes
		Threshold, // threshold a reading crosses a value and stays past it for a time
	};

	inline constexpr int MAX_SUN_OFFSET_MINUTES{ 360 };

	// Threshold trigger settings. The margin keeps a reading that hovers around the value
	// from running the schedule repeatedly; the hold time ignores short spikes.
	struct Threshold
	{
		Condition condition;
		double margin{ 1.0 };        // how far back the reading must go before the next run
		int hold_minutes{ 5 };       // how long the condition must stay met
	};

	inline constexpr double MAX_TEMPERATURE_MARGIN{ 20.0 };
	inline constexpr double MAX_SALT_MARGIN{ 1000.0 };
	inline constexpr int MAX_HOLD_MINUTES{ 1440 };

	struct Schedule
	{
		std::string uuid;
		std::string name;
		bool enabled{ true };
		TriggerType trigger{ TriggerType::Weekly };
		std::uint8_t days_of_week{ 0 };  // weekly, sun: bitmask, bit0 = Monday .. bit6 = Sunday
		int hour{ 0 };                   // weekly, once: 0..23 (local wall-clock)
		int minute{ 0 };                 // weekly, once: 0..59
		std::chrono::year_month_day date{};              // once: local calendar date
		SunEvent sun_event{ SunEvent::Sunset };          // sun
		int sun_offset_minutes{ 0 };                     // sun: negative = before the event
		Threshold threshold{};                           // threshold
		std::vector<Condition> conditions;               // all must be met when the schedule comes due
		Action action;                                   // the first, and usually only, action
		std::vector<Action> further_actions;             // a scene: sent after `action`, in order

		bool IsScene() const { return !further_actions.empty(); }
		std::size_t ActionCount() const { return 1 + further_actions.size(); }
		const Action& ActionAt(std::size_t index) const { return (0 == index) ? action : further_actions.at(index - 1); }
	};

	inline constexpr std::size_t MAX_ACTIONS{ 10 };

	// Serialise to the wire/file JSON shape (time as "HH:MM", date as "YYYY-MM-DD").
	// A weekly schedule has its days and time at the top level and no "trigger".  The
	// other kinds, and a weekly schedule with conditions, put everything in "trigger" and
	// leave the top-level fields out, so an app version that predates triggers rejects
	// them instead of running them weekly or without their conditions.  For the same
	// reason a scene has "actions" and no "action".
	nlohmann::json ToJson(const Schedule& schedule);

	// Parse + validate. Returns std::nullopt and sets `error` on any invalid
	// field (bad time, unknown action, out-of-range value). A present "uuid" is
	// preserved; an absent one yields an empty uuid (the caller assigns one).
	std::optional<Schedule> FromJson(const nlohmann::json& json, std::string& error);

}
// namespace AqualinkAutomate::Scheduling
