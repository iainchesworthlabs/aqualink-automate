#include <string>

#include <magic_enum/magic_enum.hpp>

#include "kernel/auxillary_devices/auxillary_device.h"
#include "kernel/auxillary_devices/light_description.h"
#include "kernel/auxillary_traits/auxillary_traits_types.h"

namespace AqualinkAutomate::Kernel
{

	LightDescription LightDescription::Dimmer(std::optional<uint8_t> brightness_percent)
	{
		return LightDescription{ .Type = LightTypes::Dimmer, .HasBrightness = true, .BrightnessPercent = brightness_percent };
	}

	LightDescription LightDescription::Laminar(std::optional<LightPatterns> pattern)
	{
		return LightDescription{ .Type = LightTypes::Laminar, .HasPatterns = true, .Pattern = pattern };
	}

	void WriteLightDescription(nlohmann::json& j, const LightDescription& light)
	{
		j["light_type"] = std::string{ magic_enum::enum_name(light.Type) };

		if (light.HasBrightness)
		{
			j["brightness_percent"] = light.BrightnessPercent.has_value() ? nlohmann::json(light.BrightnessPercent.value()) : nlohmann::json(nullptr);
		}

		if (light.HasPatterns)
		{
			j["light_pattern"] = light.Pattern.has_value() ? nlohmann::json(std::string{ magic_enum::enum_name(light.Pattern.value()) }) : nlohmann::json(nullptr);

			auto patterns = nlohmann::json::array();
			for (const auto name : magic_enum::enum_names<LightPatterns>())
			{
				patterns.push_back(std::string{ name });
			}
			j["light_patterns"] = std::move(patterns);
		}
	}

	void WriteLightDescription(nlohmann::json& j, const AuxillaryDevice& device)
	{
		if (const auto light = device.AuxillaryTraits.TryGet(AuxillaryTraitsTypes::LightDescriptionTrait{}); light.has_value())
		{
			WriteLightDescription(j, light.value());
		}
	}

}
// namespace AqualinkAutomate::Kernel
