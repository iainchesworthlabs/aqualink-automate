#include <chrono>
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
				{"next_cleaning", DateToJson(orp.NextCleaning)}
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
				{"next_calibration", DateToJson(ph.NextCalibration)}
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

}
// namespace AqualinkAutomate::Kernel
