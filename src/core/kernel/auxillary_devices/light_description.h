#pragma once

#include <cstdint>
#include <optional>

#include <nlohmann/json.hpp>

namespace AqualinkAutomate::Kernel
{

	class AuxillaryDevice;

	// The equipment behind a device that is a light. A light on a plain relay has no type, because
	// the panel does not tell it apart from a pump or a jet.
	enum class LightTypes
	{
		Dimmer,
		ColourLight,
		Laminar
	};

	// What a laminar pulse controller does with its lights, in the order of the panel's menu.
	enum class LightPatterns : uint8_t
	{
		NoPulse = 0x00,
		TimedSlow = 0x01,     // each 8 seconds
		TimedMedium = 0x02,   // each 4 seconds
		TimedFast = 0x03,     // each second
		RandomGroup = 0x04,
		RandomSingle = 0x05,
		PatternSlow = 0x06,
		PatternFast = 0x07
	};

	// What a light can do, and the last values that the panel or the light reported. A value is
	// empty while it is not known.
	struct LightDescription
	{
		LightTypes Type{ LightTypes::Dimmer };
		bool HasBrightness{ false };
		bool HasPatterns{ false };
		std::optional<uint8_t> BrightnessPercent;
		std::optional<LightPatterns> Pattern;

		bool operator==(const LightDescription&) const = default;

		static LightDescription Dimmer(std::optional<uint8_t> brightness_percent);
		static LightDescription Laminar(std::optional<LightPatterns> pattern);
	};

	// Write light_type, brightness_percent, light_pattern and light_patterns into an object. A field
	// is absent if the light does not have that feature, and null while the value is not known.
	void WriteLightDescription(nlohmann::json& j, const LightDescription& light);

	// As above, for a device. Does nothing if the device is not known to be a light.
	void WriteLightDescription(nlohmann::json& j, const AuxillaryDevice& device);

}
// namespace AqualinkAutomate::Kernel
