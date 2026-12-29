#pragma once

#include <cstdint>
#include <optional>

#include <nlohmann/json.hpp>

namespace AqualinkAutomate::Kernel
{

	class AuxillaryDevice;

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

	// Write the light_pattern field: the name of the pattern, or null if it is not known.
	void WriteLightPattern(nlohmann::json& j, const std::optional<LightPatterns>& pattern);

	// As above, for a device. Does nothing for a device without a pattern.
	void WriteLightPattern(nlohmann::json& j, const AuxillaryDevice& device);

}
// namespace AqualinkAutomate::Kernel
