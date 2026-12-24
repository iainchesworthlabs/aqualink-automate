#include <array>
#include <charconv>
#include <chrono>
#include <format>
#include <string_view>
#include <utility>

#include <magic_enum/magic_enum.hpp>

#include "kernel/circulation.h"
#include "scheduling/schedule.h"

namespace AqualinkAutomate::Scheduling
{
	namespace
	{
		struct ActionNamePair { ActionType type; std::string_view name; };

		constexpr std::array<ActionNamePair, 7> ACTION_NAMES
		{ {
			{ ActionType::ButtonOn, "button_on" },
			{ ActionType::ButtonOff, "button_off" },
			{ ActionType::ButtonToggle, "button_toggle" },
			{ ActionType::PoolSetpoint, "pool_setpoint" },
			{ ActionType::SpaSetpoint, "spa_setpoint" },
			{ ActionType::ChlorinatorPercent, "chlorinator_percent" },
			{ ActionType::CirculationMode, "circulation_mode" },
		} };

		constexpr bool IsButtonAction(ActionType type)
		{
			using enum ActionType;
			return type == ButtonOn || type == ButtonOff || type == ButtonToggle;
		}

		constexpr bool IsSetpointAction(ActionType type)
		{
			return type == ActionType::PoolSetpoint || type == ActionType::SpaSetpoint;
		}

		// nlohmann json.value(key, default) THROWS type_error.302 when the key is
		// PRESENT with a mismatched type (e.g. {"name": 5} read as a string). On an
		// untrusted request body that escaped FromJson as an uncaught exception (the
		// HTTP body is parsed with allow_exceptions=false, then FromJson is called
		// with no try/catch), violating the "return nullopt / set error" contract.
		// These read a present-but-wrong-typed field as ABSENT (fall back to the
		// default) so the parser can never throw — matching ControllerScheduleFromJson.
		std::string JsonStringOr(const nlohmann::json& json, const char* key, std::string fallback = {})
		{
			if (json.contains(key) && json[key].is_string()) { return json[key].get<std::string>(); }
			return fallback;
		}

		bool JsonBoolOr(const nlohmann::json& json, const char* key, bool fallback)
		{
			if (json.contains(key) && json[key].is_boolean()) { return json[key].get<bool>(); }
			return fallback;
		}

		// Parse "HH:MM" into hour/minute. Returns false on any malformation.
		bool ParseTime(std::string_view text, int& hour, int& minute)
		{
			const auto colon = text.find(':');
			if (colon == std::string_view::npos) { return false; }

			const std::string_view h = text.substr(0, colon);
			const std::string_view m = text.substr(colon + 1);
			if (h.empty() || m.empty()) { return false; }

			int hv = 0;
			int mv = 0;
			if (std::from_chars(h.data(), h.data() + h.size(), hv).ec != std::errc{}) { return false; }
			if (std::from_chars(m.data(), m.data() + m.size(), mv).ec != std::errc{}) { return false; }
			if (hv < 0 || hv > 23 || mv < 0 || mv > 59) { return false; }

			hour = hv;
			minute = mv;
			return true;
		}

		// Parse "YYYY-MM-DD" into a real calendar date. Returns false on any malformation.
		bool ParseDate(std::string_view text, std::chrono::year_month_day& date)
		{
			if (text.size() != 10 || text[4] != '-' || text[7] != '-') { return false; }

			const auto parse_number = [](std::string_view digits, int& value)
			{
				const auto* const end = digits.data() + digits.size();
				const auto [ptr, ec] = std::from_chars(digits.data(), end, value);
				return ec == std::errc{} && ptr == end && value >= 0;
			};

			int y = 0;
			int m = 0;
			int d = 0;
			if (!parse_number(text.substr(0, 4), y) || !parse_number(text.substr(5, 2), m) || !parse_number(text.substr(8, 2), d)) { return false; }

			const std::chrono::year_month_day parsed{ std::chrono::year{ y }, std::chrono::month{ static_cast<unsigned>(m) }, std::chrono::day{ static_cast<unsigned>(d) } };
			if (!parsed.ok()) { return false; }

			date = parsed;
			return true;
		}

		bool ParseDaysOfWeek(const nlohmann::json& json, Schedule& schedule, std::string& error)
		{
			if (!json.contains("days_of_week") || !json["days_of_week"].is_number_integer())
			{
				error = "days_of_week (integer bitmask) is required";
				return false;
			}
			const std::int64_t dow = json["days_of_week"].get<std::int64_t>();
			if (dow < 0 || dow > 127)
			{
				error = "days_of_week must be a 0..127 bitmask";
				return false;
			}
			schedule.days_of_week = static_cast<std::uint8_t>(dow);
			return true;
		}

		bool ParseTimeLocal(const nlohmann::json& json, Schedule& schedule, std::string& error)
		{
			if (!ParseTime(JsonStringOr(json, "time_local"), schedule.hour, schedule.minute))
			{
				error = "time_local must be a valid \"HH:MM\" string";
				return false;
			}
			return true;
		}

		bool ParseSunTrigger(const nlohmann::json& trigger, Schedule& schedule, std::string& error)
		{
			const auto event = JsonStringOr(trigger, "event");
			if (event != "sunrise" && event != "sunset")
			{
				error = "trigger.event must be \"sunrise\" or \"sunset\"";
				return false;
			}
			schedule.sun_event = (event == "sunrise") ? SunEvent::Sunrise : SunEvent::Sunset;

			if (trigger.contains("offset_minutes"))
			{
				if (!trigger["offset_minutes"].is_number_integer()
					|| trigger["offset_minutes"].get<std::int64_t>() < -MAX_SUN_OFFSET_MINUTES
					|| trigger["offset_minutes"].get<std::int64_t>() > MAX_SUN_OFFSET_MINUTES)
				{
					error = std::format("trigger.offset_minutes must be an integer from -{0} to {0}", MAX_SUN_OFFSET_MINUTES);
					return false;
				}
				schedule.sun_offset_minutes = trigger["offset_minutes"].get<int>();
			}

			return ParseDaysOfWeek(trigger, schedule, error);
		}

		bool ParseThresholdTrigger(const nlohmann::json& trigger, Schedule& schedule, std::string& error)
		{
			const auto condition = ConditionFromJson(trigger, error);
			if (!condition.has_value())
			{
				error = "trigger: " + error;
				return false;
			}

			const bool is_salt = (Reading::Salt == condition->reading);
			schedule.threshold.condition = *condition;
			schedule.threshold.margin = is_salt ? 100.0 : 1.0;

			if (trigger.contains("margin"))
			{
				const double max_margin = is_salt ? MAX_SALT_MARGIN : MAX_TEMPERATURE_MARGIN;
				if (!trigger["margin"].is_number() || !(trigger["margin"].get<double>() > 0.0) || trigger["margin"].get<double>() > max_margin)
				{
					error = std::format("trigger.margin must be more than 0 and at most {}", max_margin);
					return false;
				}
				schedule.threshold.margin = trigger["margin"].get<double>();
			}

			if (trigger.contains("hold_minutes"))
			{
				if (!trigger["hold_minutes"].is_number_integer()
					|| trigger["hold_minutes"].get<std::int64_t>() < 0
					|| trigger["hold_minutes"].get<std::int64_t>() > MAX_HOLD_MINUTES)
				{
					error = std::format("trigger.hold_minutes must be an integer from 0 to {}", MAX_HOLD_MINUTES);
					return false;
				}
				schedule.threshold.hold_minutes = trigger["hold_minutes"].get<int>();
			}

			return true;
		}

		bool ParseConditions(const nlohmann::json& json, Schedule& schedule, std::string& error)
		{
			if (!json.contains("conditions"))
			{
				return true;
			}

			const auto& conditions = json["conditions"];
			if (!conditions.is_array() || conditions.size() > MAX_CONDITIONS)
			{
				error = std::format("conditions must be an array of at most {} conditions", MAX_CONDITIONS);
				return false;
			}

			for (const auto& entry : conditions)
			{
				const auto condition = ConditionFromJson(entry, error);
				if (!condition.has_value())
				{
					error = "conditions: " + error;
					return false;
				}
				schedule.conditions.push_back(*condition);
			}
			return true;
		}

		// Parse whatever makes the schedule come due. No "trigger" means weekly.
		bool ParseTrigger(const nlohmann::json& json, Schedule& schedule, std::string& error)
		{
			if (!json.contains("trigger"))
			{
				return ParseDaysOfWeek(json, schedule, error) && ParseTimeLocal(json, schedule, error);
			}

			const auto& trigger = json["trigger"];
			const auto type = trigger.is_object() ? JsonStringOr(trigger, "type") : std::string{};

			if (type == "weekly")
			{
				// The days and time may be in the trigger or at the top level.
				const auto& source = trigger.contains("time_local") ? trigger : json;
				return ParseDaysOfWeek(source, schedule, error) && ParseTimeLocal(source, schedule, error);
			}
			if (type == "threshold")
			{
				schedule.trigger = TriggerType::Threshold;
				return ParseThresholdTrigger(trigger, schedule, error);
			}
			if (type == "once")
			{
				schedule.trigger = TriggerType::Once;
				if (!ParseDate(JsonStringOr(trigger, "date"), schedule.date))
				{
					error = "trigger.date must be a valid \"YYYY-MM-DD\" date";
					return false;
				}
				return ParseTimeLocal(trigger, schedule, error);
			}
			if (type == "sun")
			{
				schedule.trigger = TriggerType::Sun;
				return ParseSunTrigger(trigger, schedule, error);
			}

			error = "trigger.type must be \"weekly\", \"once\", \"sun\" or \"threshold\"";
			return false;
		}

		// Parse and validate the "action" object into schedule.action. Returns false and sets error on failure.
		bool ParseAction(const nlohmann::json& action_json, Schedule& schedule, std::string& error)
		{
			auto type = ActionTypeFromString(JsonStringOr(action_json, "type"));
			if (!type.has_value())
			{
				error = "action.type is unknown";
				return false;
			}
			schedule.action.type = type.value();

			if (IsButtonAction(*type))
			{
				schedule.action.target = JsonStringOr(action_json, "target");
				if (schedule.action.target.empty())
				{
					error = "action.target (device label) is required for button actions";
					return false;
				}
			}
			else if (*type == ActionType::CirculationMode)
			{
				schedule.action.target = JsonStringOr(action_json, "target");
				if (!magic_enum::enum_cast<Kernel::CirculationModes>(schedule.action.target).has_value())
				{
					error = "action.target is not a valid circulation mode";
					return false;
				}
			}
			else
			{
				if (!action_json.contains("value") || !action_json["value"].is_number_integer())
				{
					error = "action.value (integer) is required";
					return false;
				}
				schedule.action.value = action_json["value"].get<int>();

				if (IsSetpointAction(*type) && (schedule.action.value < 1 || schedule.action.value > 104))
				{
					error = "setpoint value must be 1..104";
					return false;
				}
				if (*type == ActionType::ChlorinatorPercent && (schedule.action.value < 0 || schedule.action.value > 100))
				{
					error = "chlorinator_percent value must be 0..100";
					return false;
				}
			}

			return true;
		}
	}
	// unnamed namespace

	std::string_view ActionTypeToString(ActionType type)
	{
		for (const auto& pair : ACTION_NAMES)
		{
			if (pair.type == type) { return pair.name; }
		}
		return "button_toggle";
	}

	std::optional<ActionType> ActionTypeFromString(std::string_view text)
	{
		for (const auto& pair : ACTION_NAMES)
		{
			if (pair.name == text) { return pair.type; }
		}
		return std::nullopt;
	}

	bool ControlsSameEquipment(const Action& lhs, const Action& rhs)
	{
		if (IsButtonAction(lhs.type) && IsButtonAction(rhs.type))
		{
			return lhs.target == rhs.target;
		}
		return lhs.type == rhs.type;
	}

	nlohmann::json ToJson(const Schedule& schedule)
	{
		nlohmann::json action;
		action["type"] = std::string{ ActionTypeToString(schedule.action.type) };
		if (IsButtonAction(schedule.action.type) || schedule.action.type == ActionType::CirculationMode)
		{
			action["target"] = schedule.action.target;
		}
		else
		{
			action["value"] = schedule.action.value;
		}

		nlohmann::json json{
			{ "uuid", schedule.uuid },
			{ "name", schedule.name },
			{ "enabled", schedule.enabled },
			{ "action", std::move(action) },
		};

		auto time_local = std::format("{:02d}:{:02d}", schedule.hour, schedule.minute);

		switch (schedule.trigger)
		{
		case TriggerType::Weekly:
			if (schedule.conditions.empty())
			{
				json["days_of_week"] = schedule.days_of_week;
				json["time_local"] = std::move(time_local);
			}
			else
			{
				json["trigger"] = {
					{ "type", "weekly" },
					{ "days_of_week", schedule.days_of_week },
					{ "time_local", std::move(time_local) },
				};
			}
			break;

		case TriggerType::Once:
			json["trigger"] = {
				{ "type", "once" },
				{ "date", std::format("{:04d}-{:02d}-{:02d}", static_cast<int>(schedule.date.year()), static_cast<unsigned>(schedule.date.month()), static_cast<unsigned>(schedule.date.day())) },
				{ "time_local", std::move(time_local) },
			};
			break;

		case TriggerType::Sun:
			json["trigger"] = {
				{ "type", "sun" },
				{ "event", (SunEvent::Sunrise == schedule.sun_event) ? "sunrise" : "sunset" },
				{ "offset_minutes", schedule.sun_offset_minutes },
				{ "days_of_week", schedule.days_of_week },
			};
			break;

		case TriggerType::Threshold:
			json["trigger"] = ToJson(schedule.threshold.condition);
			json["trigger"]["type"] = "threshold";
			json["trigger"]["margin"] = schedule.threshold.margin;
			json["trigger"]["hold_minutes"] = schedule.threshold.hold_minutes;
			break;
		}

		if (!schedule.conditions.empty())
		{
			json["conditions"] = nlohmann::json::array();
			for (const auto& condition : schedule.conditions)
			{
				json["conditions"].push_back(ToJson(condition));
			}
		}

		return json;
	}

	std::optional<Schedule> FromJson(const nlohmann::json& json, std::string& error)
	{
		if (!json.is_object())
		{
			error = "schedule must be a JSON object";
			return std::nullopt;
		}

		Schedule schedule;

		if (json.contains("uuid") && json["uuid"].is_string())
		{
			schedule.uuid = json["uuid"].get<std::string>();
		}

		schedule.name = JsonStringOr(json, "name");
		schedule.enabled = JsonBoolOr(json, "enabled", true);

		if (!ParseTrigger(json, schedule, error) || !ParseConditions(json, schedule, error))
		{
			return std::nullopt;
		}

		if (!json.contains("action") || !json["action"].is_object())
		{
			error = "action object is required";
			return std::nullopt;
		}

		if (!ParseAction(json["action"], schedule, error))
		{
			return std::nullopt;
		}

		return schedule;
	}

}
// namespace AqualinkAutomate::Scheduling
