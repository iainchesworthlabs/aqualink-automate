#pragma once

#include <chrono>
#include <cstdint>
#include <optional>

#include <nlohmann/json.hpp>

namespace AqualinkAutomate::Kernel
{

	enum class ChemicalFeeders : uint8_t
	{
		Unknown,
		None,
		Granular,
		Liquid,
		ErosionHighPressure,
		ErosionLowPressure,
		MBV,
		Salt
	};

	enum class PhChemicals : uint8_t
	{
		Unknown,
		Acid,
		Base
	};

	struct MonthAndDay
	{
		uint8_t Month{ 0 };
		uint8_t Day{ 0 };

		bool operator==(const MonthAndDay&) const = default;
	};

	// How long a feeder operates each time.
	struct FeedTime
	{
		std::chrono::milliseconds Duration{ 0 };    // zero if it is continuous
		bool IsContinuous{ false };

		bool operator==(const FeedTime&) const = default;
	};

	// How a chemistry controller (a ChemLink) keeps the ORP at its target.
	struct OrpControlSettings
	{
		uint16_t SetpointMillivolts{ 0 };
		uint16_t HighAlertMillivolts{ 0 };
		uint16_t LowAlertMillivolts{ 0 };
		ChemicalFeeders Feeder{ ChemicalFeeders::Unknown };
		std::optional<FeedTime> Feed;    // empty if the controller sends a code that we do not know
		uint8_t DelayMinutes{ 0 };
		bool WaitForPh{ false };
		bool StopPh{ false };
		std::optional<MonthAndDay> NextCleaning;
		bool IsCached{ false };    // from before a restart of the app, or before the controller was silent

		bool operator==(const OrpControlSettings&) const = default;
	};

	// How it keeps the pH at its target. The pH values are in tenths, as the controller sends them.
	struct PhControlSettings
	{
		uint8_t SetpointTenths{ 0 };
		uint8_t HighAlertTenths{ 0 };
		uint8_t LowAlertTenths{ 0 };
		ChemicalFeeders Feeder{ ChemicalFeeders::Unknown };
		PhChemicals Chemical{ PhChemicals::Unknown };
		std::optional<FeedTime> Feed;
		uint8_t DelayMinutes{ 0 };
		std::optional<MonthAndDay> NextCleaning;
		std::optional<MonthAndDay> NextCalibration;
		bool IsCached{ false };

		bool operator==(const PhControlSettings&) const = default;
	};

	// Each part is empty until the controller sends it.
	struct ChemistryControllerSettings
	{
		std::optional<OrpControlSettings> Orp;
		std::optional<PhControlSettings> Ph;

		bool operator==(const ChemistryControllerSettings&) const = default;

		// The same settings, with each part marked as last known.
		ChemistryControllerSettings AsCached() const;
	};

	// The "controller" object of the chemistry data, for the API, the events and MQTT.
	void to_json(nlohmann::json& j, const ChemistryControllerSettings& settings);

	// The opposite, for the equipment cache. Gives nothing for data that is not valid.
	std::optional<ChemistryControllerSettings> ChemistryControllerSettingsFromJson(const nlohmann::json& j);

}
// namespace AqualinkAutomate::Kernel
