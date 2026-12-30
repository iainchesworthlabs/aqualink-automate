#include <algorithm>
#include <array>
#include <cmath>
#include <format>
#include <limits>
#include <string_view>

#include "kernel/chemistry_controller_change.h"

namespace AqualinkAutomate::Kernel
{

	namespace
	{
		using enum ChemistrySettingIds;

		enum class ValueKinds : uint8_t
		{
			Number,
			Tenths,
			FeedTime,
			YesOrNo
		};

		struct Setting
		{
			ChemistrySettingIds id;
			std::string_view part;    // of the "controller" object
			std::string_view field;
			ValueKinds kind;
			int minimum;
			int maximum;
			int step;
		};

		// The ranges and steps of the panel's menu, REV T.0.1 (docs/alwin32/aquatemp-wtrmatic.md).
		constexpr std::array SETTINGS
		{
			Setting{ OrpSetpoint,  "orp", "setpoint_mv",   ValueKinds::Number,   200, 900, 10 },
			Setting{ OrpHighAlert, "orp", "high_alert_mv", ValueKinds::Number,   650, 950, 10 },
			Setting{ OrpLowAlert,  "orp", "low_alert_mv",  ValueKinds::Number,   100, 640, 10 },
			Setting{ OrpFeedTime,  "orp", "feed_seconds",  ValueKinds::FeedTime, 0, 0, 0 },
			Setting{ OrpDelay,     "orp", "delay_minutes", ValueKinds::Number,   1, 99, 1 },
			Setting{ OrpWaitForPh, "orp", "wait_for_ph",   ValueKinds::YesOrNo,  0, 1, 1 },
			Setting{ OrpStopPh,    "orp", "stop_ph",       ValueKinds::YesOrNo,  0, 1, 1 },
			Setting{ PhSetpoint,   "ph",  "setpoint",      ValueKinds::Tenths,   70, 82, 1 },
			Setting{ PhHighAlert,  "ph",  "high_alert",    ValueKinds::Tenths,   75, 84, 1 },
			Setting{ PhLowAlert,   "ph",  "low_alert",     ValueKinds::Tenths,   68, 74, 1 },
			Setting{ PhFeedTime,   "ph",  "feed_seconds",  ValueKinds::FeedTime, 0, 0, 0 },
			Setting{ PhDelay,      "ph",  "delay_minutes", ValueKinds::Number,   1, 99, 1 }
		};

		constexpr std::string_view CONTINUOUS_FIELD{ "feed_continuous" };
		constexpr double MILLISECONDS_PER_SECOND{ 1000.0 };
		constexpr double TENTHS_PER_UNIT{ 10.0 };

		// Milliseconds, in the order of the menu.
		constexpr std::array FEED_TIMES{ 500, 1'000, 2'000, 3'000, 4'000, 5'000, 10'000, 15'000, 20'000, 30'000, 60'000, 120'000, 180'000, 240'000, 300'000, 600'000, 900'000, CONTINUOUS_FEED };

		const Setting& Find(ChemistrySettingIds id)
		{
			return *std::ranges::find(SETTINGS, id, &Setting::id);
		}

		std::optional<int> FeedValue(const std::optional<FeedTime>& feed)
		{
			if (!feed.has_value())
			{
				return std::nullopt;
			}
			return feed->IsContinuous ? CONTINUOUS_FEED : static_cast<int>(feed->Duration.count());
		}

		// Accepts only a number that is exact in the unit of the panel: 7.45 is not 7.5.
		std::optional<int> ExactValue(const nlohmann::json& j, double units)
		{
			constexpr double LARGEST{ 1e7 };
			constexpr double TOLERANCE{ 1e-6 };

			if (!j.is_number())
			{
				return std::nullopt;
			}
			const double value = j.get<double>() * units;
			const bool is_exact = (std::abs(value) < LARGEST) && (std::abs(value - std::round(value)) < TOLERANCE);
			return is_exact ? std::optional{ static_cast<int>(std::lround(value)) } : std::nullopt;
		}

		std::optional<int> ValueFromJson(const Setting& setting, const nlohmann::json& j)
		{
			switch (setting.kind)
			{
			case ValueKinds::Tenths:
				return ExactValue(j, TENTHS_PER_UNIT);

			case ValueKinds::FeedTime:
			{
				// Zero is the internal value for continuous, which has its own field.
				const auto value = ExactValue(j, MILLISECONDS_PER_SECOND);
				return (CONTINUOUS_FEED == value) ? std::nullopt : value;
			}

			case ValueKinds::YesOrNo:
				return j.is_boolean() ? std::optional{ j.get<bool>() ? 1 : 0 } : std::nullopt;

			case ValueKinds::Number:
			default:
				return ExactValue(j, 1.0);
			}
		}

		nlohmann::json ValueToJson(const Setting& setting, int value)
		{
			switch (setting.kind)
			{
			case ValueKinds::Tenths:   return value / TENTHS_PER_UNIT;
			case ValueKinds::FeedTime: return value / MILLISECONDS_PER_SECOND;
			case ValueKinds::YesOrNo:  return 0 != value;
			case ValueKinds::Number:
			default:                   return value;
			}
		}

		// Adds the fields of one part. False if one of them is not correct.
		bool AddPart(ChemistryControllerChange& change, std::string_view part, const nlohmann::json& fields)
		{
			if (!fields.is_object() || fields.empty())
			{
				return false;
			}

			for (const auto& [name, value] : fields.items())
			{
				const bool is_continuous = (CONTINUOUS_FIELD == name);
				if (is_continuous && (value != true))
				{
					return false;    // to end a continuous feed, the request must have a feed time
				}

				const std::string_view field{ is_continuous ? std::string_view{ "feed_seconds" } : std::string_view{ name } };
				const auto setting = std::ranges::find_if(SETTINGS, [&](const Setting& entry) { return (entry.part == part) && (entry.field == field); });
				if (SETTINGS.end() == setting)
				{
					return false;
				}

				const auto new_value = is_continuous ? std::optional{ CONTINUOUS_FEED } : ValueFromJson(*setting, value);
				if (!new_value.has_value() || !change.emplace(setting->id, new_value.value()).second)
				{
					return false;
				}
			}
			return true;
		}
	}
	// unnamed namespace

	std::optional<int> ValueOf(const ChemistryControllerSettings& settings, ChemistrySettingIds id)
	{
		const auto from_orp = [&settings](auto read) -> std::optional<int> { return settings.Orp.has_value() ? std::optional<int>{ read(settings.Orp.value()) } : std::nullopt; };
		const auto from_ph = [&settings](auto read) -> std::optional<int> { return settings.Ph.has_value() ? std::optional<int>{ read(settings.Ph.value()) } : std::nullopt; };

		switch (id)
		{
		case OrpSetpoint:  return from_orp([](const auto& orp) { return orp.SetpointMillivolts; });
		case OrpHighAlert: return from_orp([](const auto& orp) { return orp.HighAlertMillivolts; });
		case OrpLowAlert:  return from_orp([](const auto& orp) { return orp.LowAlertMillivolts; });
		case OrpFeedTime:  return settings.Orp.has_value() ? FeedValue(settings.Orp->Feed) : std::nullopt;
		case OrpDelay:     return from_orp([](const auto& orp) { return orp.DelayMinutes; });
		case OrpWaitForPh: return from_orp([](const auto& orp) { return orp.WaitForPh ? 1 : 0; });
		case OrpStopPh:    return from_orp([](const auto& orp) { return orp.StopPh ? 1 : 0; });
		case PhSetpoint:   return from_ph([](const auto& ph) { return ph.SetpointTenths; });
		case PhHighAlert:  return from_ph([](const auto& ph) { return ph.HighAlertTenths; });
		case PhLowAlert:   return from_ph([](const auto& ph) { return ph.LowAlertTenths; });
		case PhFeedTime:   return settings.Ph.has_value() ? FeedValue(settings.Ph->Feed) : std::nullopt;
		case PhDelay:      return from_ph([](const auto& ph) { return ph.DelayMinutes; });
		default:           return std::nullopt;
		}
	}

	std::vector<int> PossibleValues(ChemistrySettingIds id)
	{
		const auto& setting = Find(id);
		if (ValueKinds::FeedTime == setting.kind)
		{
			return { FEED_TIMES.begin(), FEED_TIMES.end() };
		}

		std::vector<int> values;
		for (int value = setting.minimum; value <= setting.maximum; value += setting.step)
		{
			values.push_back(value);
		}
		return values;
	}

	bool IsPossible(const ChemistryControllerChange& change)
	{
		return !change.empty() && std::ranges::all_of(change, [](const auto& entry) { return std::ranges::contains(PossibleValues(entry.first), entry.second); });
	}

	ChemistryControllerChange PresentValues(const ChemistryControllerSettings& settings)
	{
		ChemistryControllerChange values;
		for (const auto& setting : SETTINGS)
		{
			if (const auto value = ValueOf(settings, setting.id); value.has_value())
			{
				values.emplace(setting.id, value.value());
			}
		}
		return values;
	}

	bool KeepsTargetBetweenAlerts(const ChemistryControllerChange& present, const ChemistryControllerChange& change)
	{
		const auto is_correct = [&](ChemistrySettingIds low, ChemistrySettingIds target, ChemistrySettingIds high)
		{
			if (!change.contains(low) && !change.contains(target) && !change.contains(high))
			{
				return true;
			}

			const auto value_of = [&](ChemistrySettingIds id, int if_unknown)
			{
				const auto changed = change.find(id);
				const auto now = present.find(id);
				return (change.end() != changed) ? changed->second : ((present.end() != now) ? now->second : if_unknown);
			};
			constexpr int LOWEST{ std::numeric_limits<int>::min() };
			constexpr int HIGHEST{ std::numeric_limits<int>::max() };
			const int low_value = value_of(low, LOWEST);
			const int high_value = value_of(high, HIGHEST);
			return (low_value < value_of(target, HIGHEST)) && (value_of(target, LOWEST) < high_value) && (low_value < high_value);
		};
		return is_correct(OrpLowAlert, OrpSetpoint, OrpHighAlert) && is_correct(PhLowAlert, PhSetpoint, PhHighAlert);
	}

	bool IsReported(const ChemistryControllerSettings& settings, const ChemistryControllerChange& change)
	{
		return std::ranges::all_of(change, [&settings](const auto& entry)
		{
			const bool is_orp = ("orp" == Find(entry.first).part);
			const bool is_cached = is_orp ? (settings.Orp.has_value() && settings.Orp->IsCached) : (settings.Ph.has_value() && settings.Ph->IsCached);
			return !is_cached && (ValueOf(settings, entry.first) == entry.second);
		});
	}

	std::string Describe(const ChemistryControllerChange& change)
	{
		std::string text;
		for (const auto& [id, value] : change)
		{
			const auto& setting = Find(id);
			const bool is_continuous = (ValueKinds::FeedTime == setting.kind) && (CONTINUOUS_FEED == value);
			text += std::format("{}{}.{}={}", text.empty() ? "" : ", ", setting.part, setting.field, is_continuous ? "continuous" : ValueToJson(setting, value).dump());
		}
		return text;
	}

	nlohmann::json PossibleValuesToJson()
	{
		nlohmann::json possible;
		for (const auto& setting : SETTINGS)
		{
			auto values = nlohmann::json::array();
			for (const auto value : PossibleValues(setting.id))
			{
				if ((ValueKinds::FeedTime != setting.kind) || (CONTINUOUS_FEED != value))
				{
					values.push_back(ValueToJson(setting, value));
				}
			}
			possible[setting.part][setting.field] = std::move(values);
		}
		return possible;
	}

	std::optional<ChemistryControllerChange> ChemistryControllerChangeFromJson(const nlohmann::json& j)
	{
		if (!j.is_object())
		{
			return std::nullopt;
		}

		ChemistryControllerChange change;
		for (const auto& [part, fields] : j.items())
		{
			if (!AddPart(change, part, fields))
			{
				return std::nullopt;
			}
		}
		return IsPossible(change) ? std::optional{ std::move(change) } : std::nullopt;
	}

}
// namespace AqualinkAutomate::Kernel
