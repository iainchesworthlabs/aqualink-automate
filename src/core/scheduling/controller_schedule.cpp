#include <algorithm>
#include <charconv>
#include <format>
#include <iterator>
#include <string>

#include "scheduling/controller_schedule.h"
#include "utility/case_insensitive_comparision.h"
#include "utility/json_integer.h"

namespace AqualinkAutomate::Scheduling
{

	namespace
	{
		// Parse "HH:MM" (24-hour) into hour/minute; false on any malformed field.
		bool ParseHhMm(const std::string& text, int& out_hour, int& out_minute)
		{
			const auto colon = text.find(':');
			if (colon == std::string::npos) { return false; }

			const auto h = std::string_view(text).substr(0, colon);
			const auto m = std::string_view(text).substr(colon + 1);
			int hour = 0;
			int minute = 0;
			if (h.empty() || m.empty()) { return false; }
			if (std::from_chars(h.data(), h.data() + h.size(), hour).ec != std::errc{}) { return false; }
			if (std::from_chars(m.data(), m.data() + m.size(), minute).ec != std::errc{}) { return false; }
			if (hour < 0 || hour > 23 || minute < 0 || minute > 59) { return false; }
			out_hour = hour;
			out_minute = minute;
			return true;
		}
	}

	std::string_view ControllerScheduleStatusToString(ControllerScheduleStatus status)
	{
		using enum ControllerScheduleStatus;

		switch (status)
		{
		case Available:      return "available";
		case PendingCapture: return "pending_capture";
		case Unsupported:    return "unsupported";
		}
		return "pending_capture";
	}

	nlohmann::json ToJson(const ControllerSchedule& schedule)
	{
		return nlohmann::json{
			{ "id", schedule.id },
			{ "name", schedule.name },
			{ "target", schedule.target },
			{ "group", schedule.group },
			{ "enabled", schedule.enabled },
			{ "days_of_week", schedule.days_of_week },
			{ "on_local", std::format("{:02d}:{:02d}", schedule.on_hour, schedule.on_minute) },
			{ "off_local", std::format("{:02d}:{:02d}", schedule.off_hour, schedule.off_minute) },
		};
	}

	std::optional<ControllerSchedule> ControllerScheduleFromJson(const nlohmann::json& json, std::string& error)
	{
		if (!json.is_object())
		{
			error = "body must be a JSON object";
			return std::nullopt;
		}

		ControllerSchedule schedule;

		if (!json.contains("target") || !json["target"].is_string() || json["target"].get<std::string>().empty())
		{
			error = "target is required and must be a non-empty string";
			return std::nullopt;
		}
		schedule.target = json["target"].get<std::string>();

		if (!json.contains("days_of_week") || !json["days_of_week"].is_number_integer())
		{
			error = "days_of_week is required and must be an integer bitmask";
			return std::nullopt;
		}
		const auto days = Utility::IntegerInRange<std::uint8_t>(json["days_of_week"], 0, 0x7f);
		if (!days.has_value())
		{
			error = "days_of_week must be in the range 0..127";
			return std::nullopt;
		}
		schedule.days_of_week = days.value();

		if (!json.contains("on_local") || !json["on_local"].is_string() || !ParseHhMm(json["on_local"].get<std::string>(), schedule.on_hour, schedule.on_minute))
		{
			error = "on_local is required and must be a valid \"HH:MM\" time";
			return std::nullopt;
		}
		if (!json.contains("off_local") || !json["off_local"].is_string() || !ParseHhMm(json["off_local"].get<std::string>(), schedule.off_hour, schedule.off_minute))
		{
			error = "off_local is required and must be a valid \"HH:MM\" time";
			return std::nullopt;
		}

		if (json.contains("name") && json["name"].is_string()) { schedule.name = json["name"].get<std::string>(); }
		if (json.contains("group") && json["group"].is_string()) { schedule.group = json["group"].get<std::string>(); }
		schedule.enabled = true;
		return schedule;
	}

	namespace
	{
		constexpr char FILTRATION_RUN_KEY[] = "filtration_run";
	}

	nlohmann::json FiltrationRunToJson(const ControllerSchedule& program)
	{
		return nlohmann::json{ { FILTRATION_RUN_KEY, ToJson(program) } };
	}

	bool IsFiltrationRunEntry(const nlohmann::json& entry)
	{
		return entry.is_object() && entry.contains(FILTRATION_RUN_KEY);
	}

	std::optional<ControllerSchedule> FiltrationRunFromJson(const nlohmann::json& entry, std::string& error)
	{
		return ControllerScheduleFromJson(entry.at(FILTRATION_RUN_KEY), error);
	}

	bool IsSameProgram(const ControllerSchedule& a, const ControllerSchedule& b)
	{
		constexpr std::uint8_t ALL_DAYS{ 0x7f };
		return Utility::EqualsCaseInsensitive(a.target, b.target)
			&& ((a.days_of_week & ALL_DAYS) == (b.days_of_week & ALL_DAYS))
			&& (a.on_hour == b.on_hour) && (a.on_minute == b.on_minute)
			&& (a.off_hour == b.off_hour) && (a.off_minute == b.off_minute);
	}

	void ControllerScheduleStore::UpdateTarget(const std::string& target, const ControllerSchedule* on_screen, std::size_t count, std::vector<ControllerSchedule> known)
	{
		const auto is_target = [&target](const ControllerSchedule& entry) { return Utility::EqualsCaseInsensitive(entry.target, target); };

		m_Status = ControllerScheduleStatus::Available;

		if ((nullptr != on_screen)
			&& (static_cast<std::size_t>(std::ranges::count_if(m_Schedules, is_target)) == count)
			&& std::ranges::any_of(m_Schedules, [on_screen](const ControllerSchedule& entry) { return IsSameProgram(entry, *on_screen); }))
		{
			NotifyChanged();
			return;
		}

		// Put the new entries where the equipment's old ones were, so the list order is stable.
		const auto position = std::ranges::distance(m_Schedules.begin(), std::ranges::find_if(m_Schedules, is_target));
		std::erase_if(m_Schedules, is_target);
		m_Schedules.insert(m_Schedules.begin() + std::min<std::ptrdiff_t>(position, std::ssize(m_Schedules)),
			std::make_move_iterator(known.begin()), std::make_move_iterator(known.end()));
		NotifyChanged();
	}

}
// namespace AqualinkAutomate::Scheduling
