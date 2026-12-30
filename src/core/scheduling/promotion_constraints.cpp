#include "scheduling/promotion_constraints.h"

#include <bit>

namespace AqualinkAutomate::Scheduling
{

	namespace
	{
		constexpr std::uint8_t DAYS_ALL      = 0x7f;
		constexpr std::uint8_t DAYS_WEEKDAYS = 0x1f; // Mon-Fri (bits 0..4)
		constexpr std::uint8_t DAYS_WEEKENDS = 0x60; // Sat+Sun (bits 5,6)

		constexpr bool TimeInRange(int hour, int minute)
		{
			return hour >= 0 && hour <= 23 && minute >= 0 && minute <= 59;
		}
	}

	std::string_view ControllerDaySelectionToString(ControllerDaySelection selection)
	{
		using enum ControllerDaySelection;
		switch (selection)
		{
		case AllDays:        return "all_days";
		case Weekdays:       return "weekdays";
		case Weekends:       return "weekends";
		case SingleDay:      return "single_day";
		case NotExpressible: return "not_expressible";
		}
		return "not_expressible";
	}

	ControllerDaySelection ClassifyDaySelection(std::uint8_t days_of_week)
	{
		using enum ControllerDaySelection;

		const std::uint8_t days = days_of_week & DAYS_ALL; // ignore any bits above the 7 weekdays

		if (days == 0)             { return NotExpressible; }
		if (days == DAYS_ALL)      { return AllDays; }
		if (days == DAYS_WEEKDAYS) { return Weekdays; }
		if (days == DAYS_WEEKENDS) { return Weekends; }
		if (std::popcount(days) == 1) { return SingleDay; }

		return NotExpressible;
	}

	std::string_view PromotionBlockerToString(PromotionBlocker blocker)
	{
		using enum PromotionBlocker;
		switch (blocker)
		{
		case TargetMissing:              return "target_missing";
		case ActionNotOnOff:             return "action_not_on_off";
		case DaySelectionNotExpressible: return "day_selection_not_expressible";
		case TimeInvalid:                return "time_invalid";
		}
		return "target_missing";
	}

	PromotionResult CheckControllerCandidate(const ControllerSchedule& candidate)
	{
		PromotionResult result;
		result.day_selection = ClassifyDaySelection(candidate.days_of_week);

		if (candidate.target.empty())
		{
			result.blockers.push_back(PromotionBlocker::TargetMissing);
		}
		if (!TimeInRange(candidate.on_hour, candidate.on_minute) ||
			!TimeInRange(candidate.off_hour, candidate.off_minute))
		{
			result.blockers.push_back(PromotionBlocker::TimeInvalid);
		}
		if (result.day_selection == ControllerDaySelection::NotExpressible)
		{
			result.blockers.push_back(PromotionBlocker::DaySelectionNotExpressible);
		}

		result.promotable = result.blockers.empty();
		return result;
	}

	bool IsControllerRepresentableAction(ActionType type)
	{
		return type == ActionType::ButtonOn || type == ActionType::ButtonOff;
	}

	bool FitsControllerProgram(const Schedule& schedule)
	{
		return TriggerType::Weekly == schedule.trigger && schedule.conditions.empty() && !schedule.IsScene();
	}

	std::uint8_t NextDay(std::uint8_t days_of_week)
	{
		constexpr unsigned ALL_DAYS{ 0x7f };
		constexpr unsigned SUNDAY_BIT{ 6 };
		const unsigned days = days_of_week & ALL_DAYS;
		return static_cast<std::uint8_t>(((days << 1) | (days >> SUNDAY_BIT)) & ALL_DAYS);
	}

	std::uint8_t SpanOffDays(std::uint8_t on_days, int on_minute_of_day, int off_minute_of_day)
	{
		return (off_minute_of_day < on_minute_of_day) ? NextDay(on_days) : on_days;
	}

	std::optional<SchedulePair> SplitProgram(const ControllerSchedule& program, std::string& error)
	{
		if (program.target.empty() || (0 == program.days_of_week))
		{
			error = "the program has no equipment or no days";
			return std::nullopt;
		}

		const int on_minute_of_day = (program.on_hour * 60) + program.on_minute;
		const int off_minute_of_day = (program.off_hour * 60) + program.off_minute;
		if (on_minute_of_day == off_minute_of_day)
		{
			error = "the program turns on and off at the same time";
			return std::nullopt;
		}

		SchedulePair pair;
		pair.on.name = program.name.empty() ? program.target : program.name;
		pair.on.enabled = true;
		pair.on.days_of_week = program.days_of_week;
		pair.on.hour = program.on_hour;
		pair.on.minute = program.on_minute;
		pair.on.action.type = ActionType::ButtonOn;
		pair.on.action.target = program.target;

		pair.off = pair.on;
		pair.off.days_of_week = SpanOffDays(program.days_of_week, on_minute_of_day, off_minute_of_day);
		pair.off.hour = program.off_hour;
		pair.off.minute = program.off_minute;
		pair.off.action.type = ActionType::ButtonOff;
		return pair;
	}

	std::optional<ControllerSchedule> BuildPromotionCandidate(const Schedule& on_schedule, const Schedule& off_schedule, std::string& error)
	{
		if (on_schedule.action.type != ActionType::ButtonOn)
		{
			error = "the ON schedule must be a button_on action";
			return std::nullopt;
		}
		if (off_schedule.action.type != ActionType::ButtonOff)
		{
			error = "the OFF schedule must be a button_off action";
			return std::nullopt;
		}
		if (!FitsControllerProgram(on_schedule) || !FitsControllerProgram(off_schedule))
		{
			error = "only weekly schedules with one action and no conditions can be stored on the controller";
			return std::nullopt;
		}
		if (on_schedule.action.target.empty() || !ControlsSameEquipment(on_schedule.action, off_schedule.action))
		{
			error = "the ON and OFF schedules must drive the same target device";
			return std::nullopt;
		}

		const int on_minute_of_day = (on_schedule.hour * 60) + on_schedule.minute;
		const int off_minute_of_day = (off_schedule.hour * 60) + off_schedule.minute;
		if (on_minute_of_day == off_minute_of_day)
		{
			error = "the ON and OFF schedules must run at different times";
			return std::nullopt;
		}
		if (off_schedule.days_of_week != SpanOffDays(on_schedule.days_of_week, on_minute_of_day, off_minute_of_day))
		{
			error = "the OFF schedule must run on the day the span ends (the next day for an overnight span)";
			return std::nullopt;
		}

		ControllerSchedule candidate;
		candidate.target = on_schedule.action.target;
		candidate.days_of_week = on_schedule.days_of_week;
		candidate.on_hour = on_schedule.hour;
		candidate.on_minute = on_schedule.minute;
		candidate.off_hour = off_schedule.hour;
		candidate.off_minute = off_schedule.minute;
		candidate.enabled = true;
		return candidate;
	}

}
// namespace AqualinkAutomate::Scheduling
