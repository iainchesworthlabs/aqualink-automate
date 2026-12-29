#include <charconv>
#include <chrono>
#include <cmath>
#include <format>
#include <string>

#include <magic_enum/magic_enum.hpp>

#include "kernel/chemistry_controller_settings.h"

namespace AqualinkAutomate::Kernel
{

	namespace
	{
		// The controller sends no year.
		nlohmann::json DateToJson(const std::optional<MonthAndDay>& date)
		{
			return date.has_value() ? nlohmann::json(std::format("{:02}-{:02}", date->Month, date->Day)) : nlohmann::json(nullptr);
		}

		nlohmann::json FeedToJson(const std::optional<FeedTime>& feed)
		{
			const bool has_duration = feed.has_value() && !feed->IsContinuous;
			return has_duration ? nlohmann::json(std::chrono::duration<double>(feed->Duration).count()) : nlohmann::json(nullptr);
		}

		nlohmann::json ContinuousToJson(const std::optional<FeedTime>& feed)
		{
			return feed.has_value() ? nlohmann::json(feed->IsContinuous) : nlohmann::json(nullptr);
		}

		template<typename ENUM_TYPE>
		std::string Name(ENUM_TYPE value)
		{
			return std::string{ magic_enum::enum_name(value) };
		}

		nlohmann::json OrpToJson(const OrpControlSettings& orp)
		{
			return {
				{"setpoint_mv", orp.SetpointMillivolts},
				{"high_alert_mv", orp.HighAlertMillivolts},
				{"low_alert_mv", orp.LowAlertMillivolts},
				{"feeder", Name(orp.Feeder)},
				{"feed_seconds", FeedToJson(orp.Feed)},
				{"feed_continuous", ContinuousToJson(orp.Feed)},
				{"delay_minutes", orp.DelayMinutes},
				{"wait_for_ph", orp.WaitForPh},
				{"stop_ph", orp.StopPh},
				{"next_cleaning", DateToJson(orp.NextCleaning)},
				{"cached", orp.IsCached}
			};
		}

		nlohmann::json PhToJson(const PhControlSettings& ph)
		{
			return {
				{"setpoint", ph.SetpointTenths / 10.0},
				{"high_alert", ph.HighAlertTenths / 10.0},
				{"low_alert", ph.LowAlertTenths / 10.0},
				{"feeder", Name(ph.Feeder)},
				{"chemical", Name(ph.Chemical)},
				{"feed_seconds", FeedToJson(ph.Feed)},
				{"feed_continuous", ContinuousToJson(ph.Feed)},
				{"delay_minutes", ph.DelayMinutes},
				{"next_cleaning", DateToJson(ph.NextCleaning)},
				{"next_calibration", DateToJson(ph.NextCalibration)},
				{"cached", ph.IsCached}
			};
		}

		std::optional<MonthAndDay> DateFromJson(const nlohmann::json& j)
		{
			if (!j.is_string())
			{
				return std::nullopt;
			}

			const auto text = j.get<std::string>();
			MonthAndDay date;
			const auto* end = text.data() + text.size();
			const auto month = std::from_chars(text.data(), end, date.Month);
			if ((std::errc{} != month.ec) || (end == month.ptr) || ('-' != *month.ptr))
			{
				return std::nullopt;
			}
			const auto day = std::from_chars(month.ptr + 1, end, date.Day);
			return ((std::errc{} == day.ec) && (end == day.ptr)) ? std::optional{ date } : std::nullopt;
		}

		std::optional<FeedTime> FeedFromJson(const nlohmann::json& part)
		{
			if (!part.at("feed_continuous").is_boolean())
			{
				return std::nullopt;
			}
			if (part.at("feed_continuous").get<bool>())
			{
				return FeedTime{ .IsContinuous = true };
			}
			return FeedTime{ .Duration = std::chrono::round<std::chrono::milliseconds>(std::chrono::duration<double>(part.at("feed_seconds").get<double>())) };
		}

		uint8_t TenthsFromJson(const nlohmann::json& j)
		{
			return static_cast<uint8_t>(std::lround(j.get<double>() * 10.0));
		}

		template<typename ENUM_TYPE>
		ENUM_TYPE ValueFromJson(const nlohmann::json& j)
		{
			return magic_enum::enum_cast<ENUM_TYPE>(j.get<std::string>()).value_or(ENUM_TYPE::Unknown);
		}

		OrpControlSettings OrpFromJson(const nlohmann::json& orp)
		{
			return {
				.SetpointMillivolts = orp.at("setpoint_mv").get<uint16_t>(),
				.HighAlertMillivolts = orp.at("high_alert_mv").get<uint16_t>(),
				.LowAlertMillivolts = orp.at("low_alert_mv").get<uint16_t>(),
				.Feeder = ValueFromJson<ChemicalFeeders>(orp.at("feeder")),
				.Feed = FeedFromJson(orp),
				.DelayMinutes = orp.at("delay_minutes").get<uint8_t>(),
				.WaitForPh = orp.at("wait_for_ph").get<bool>(),
				.StopPh = orp.at("stop_ph").get<bool>(),
				.NextCleaning = DateFromJson(orp.at("next_cleaning"))
			};
		}

		PhControlSettings PhFromJson(const nlohmann::json& ph)
		{
			return {
				.SetpointTenths = TenthsFromJson(ph.at("setpoint")),
				.HighAlertTenths = TenthsFromJson(ph.at("high_alert")),
				.LowAlertTenths = TenthsFromJson(ph.at("low_alert")),
				.Feeder = ValueFromJson<ChemicalFeeders>(ph.at("feeder")),
				.Chemical = ValueFromJson<PhChemicals>(ph.at("chemical")),
				.Feed = FeedFromJson(ph),
				.DelayMinutes = ph.at("delay_minutes").get<uint8_t>(),
				.NextCleaning = DateFromJson(ph.at("next_cleaning")),
				.NextCalibration = DateFromJson(ph.at("next_calibration"))
			};
		}
	}
	// unnamed namespace

	void to_json(nlohmann::json& j, const ChemistryControllerSettings& settings)
	{
		j = {
			{"orp", settings.Orp.has_value() ? OrpToJson(settings.Orp.value()) : nlohmann::json(nullptr)},
			{"ph", settings.Ph.has_value() ? PhToJson(settings.Ph.value()) : nlohmann::json(nullptr)}
		};
	}

	std::optional<ChemistryControllerSettings> ChemistryControllerSettingsFromJson(const nlohmann::json& j)
	{
		if (!j.is_object())
		{
			return std::nullopt;
		}

		try
		{
			ChemistryControllerSettings settings;
			if (j.contains("orp") && j["orp"].is_object())
			{
				settings.Orp = OrpFromJson(j["orp"]);
			}
			if (j.contains("ph") && j["ph"].is_object())
			{
				settings.Ph = PhFromJson(j["ph"]);
			}
			return (settings.Orp.has_value() || settings.Ph.has_value()) ? std::optional{ settings.AsCached() } : std::nullopt;
		}
		catch (const nlohmann::json::exception&)
		{
			return std::nullopt;
		}
	}

	ChemistryControllerSettings ChemistryControllerSettings::AsCached() const
	{
		auto settings = *this;
		if (settings.Orp.has_value())
		{
			settings.Orp->IsCached = true;
		}
		if (settings.Ph.has_value())
		{
			settings.Ph->IsCached = true;
		}
		return settings;
	}

}
// namespace AqualinkAutomate::Kernel
