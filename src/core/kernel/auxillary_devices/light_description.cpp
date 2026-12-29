#include <algorithm>
#include <array>
#include <string>

#include <magic_enum/magic_enum.hpp>

#include "kernel/auxillary_devices/auxillary_device.h"
#include "kernel/auxillary_devices/light_description.h"
#include "kernel/auxillary_traits/auxillary_traits_types.h"

namespace AqualinkAutomate::Kernel
{

	namespace
	{
		using std::string_view_literals::operator""sv;

		// Read from the menus of a T.0.1 panel program, which has room for "Caribbean Blu" only.
		constexpr std::array JANDY_COLORS{ "Alpine White"sv, "Sky Blue"sv, "Cobalt Blue"sv, "Caribbean Blue"sv, "Spring Green"sv, "Emerald Green"sv, "Emerald Rose"sv, "Magenta"sv, "Garnet Red"sv, "Violet"sv, "Color Splash"sv };
		constexpr std::array JANDY_LED{ "Alpine White"sv, "Sky Blue"sv, "Cobalt Blue"sv, "Caribbean Blue"sv, "Spring Green"sv, "Emerald Green"sv, "Emerald Rose"sv, "Magenta"sv, "Violet"sv, "Slow Splash"sv, "Fast Splash"sv, "USA!!!"sv, "Fat Tuesday"sv, "Disco Tech"sv };
		constexpr std::array COLOR_LOGIC{ "Voodoo Lounge"sv, "Deep Blue Sea"sv, "Afternoon Skies"sv, "Emerald"sv, "Sangria"sv, "Cloud White"sv, "Twilight"sv, "Tranquility"sv, "Gemstone"sv, "USA!"sv, "Mardi Gras"sv, "Cool Cabaret"sv };
		constexpr std::array INTELLIBRITE{ "SAm"sv, "Party"sv, "Romance"sv, "Caribbean"sv, "American"sv, "Cal Sunset"sv, "Royal"sv, "Blue"sv, "Green"sv, "Red"sv, "White"sv, "Magenta"sv };
		constexpr std::array SAM_SAL{ "White"sv, "Light Green"sv, "Green"sv, "Cyan"sv, "Blue"sv, "Lavender"sv, "Magenta"sv, "Light Magenta"sv, "Color Splash"sv };
	}
	// unnamed namespace

	std::span<const std::string_view> ColoursOf(LightModels model)
	{
		switch (model)
		{
		case LightModels::SamSal:
			return SAM_SAL;
		case LightModels::JandyColors:
			return JANDY_COLORS;
		case LightModels::JandyLed:
			return JANDY_LED;
		case LightModels::ColorLogic:
			return COLOR_LOGIC;
		case LightModels::IntelliBrite:
			return INTELLIBRITE;
		default:
			return {};
		}
	}

	LightDescription LightDescription::Dimmer(std::optional<uint8_t> brightness_percent)
	{
		return LightDescription{ .Type = LightTypes::Dimmer, .HasBrightness = true, .BrightnessPercent = brightness_percent };
	}

	LightDescription LightDescription::ColourLight(std::optional<LightModels> model)
	{
		const bool has_known_colours = model.has_value() && !ColoursOf(model.value()).empty();
		return LightDescription{ .Type = LightTypes::ColourLight, .HasPatterns = has_known_colours, .Model = model };
	}

	LightDescription LightDescription::Laminar(std::optional<LightPatterns> pattern)
	{
		return LightDescription{ .Type = LightTypes::Laminar, .HasPatterns = true, .Pattern = pattern };
	}

	void WriteLightDescription(nlohmann::json& j, const LightDescription& light)
	{
		j["light_type"] = std::string{ magic_enum::enum_name(light.Type) };

		if (light.Model.has_value())
		{
			j["light_model"] = std::string{ magic_enum::enum_name(light.Model.value()) };
		}

		if (light.HasBrightness)
		{
			j["brightness_percent"] = light.BrightnessPercent.has_value() ? nlohmann::json(light.BrightnessPercent.value()) : nlohmann::json(nullptr);
		}

		if (light.HasPatterns)
		{
			j["light_pattern"] = light.Pattern.has_value() ? nlohmann::json(std::string{ magic_enum::enum_name(light.Pattern.value()) }) : nlohmann::json(nullptr);

			auto patterns = nlohmann::json::array();
			const auto add = [&patterns](std::string_view name) { patterns.push_back(std::string{ name }); };
			if (light.Model.has_value())
			{
				std::ranges::for_each(ColoursOf(light.Model.value()), add);
			}
			else
			{
				std::ranges::for_each(magic_enum::enum_names<LightPatterns>(), add);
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
