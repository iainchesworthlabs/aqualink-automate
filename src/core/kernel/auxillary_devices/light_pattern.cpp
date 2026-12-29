#include <string>

#include <magic_enum/magic_enum.hpp>

#include "kernel/auxillary_devices/auxillary_device.h"
#include "kernel/auxillary_devices/light_pattern.h"
#include "kernel/auxillary_traits/auxillary_traits_types.h"

namespace AqualinkAutomate::Kernel
{

	void WriteLightPattern(nlohmann::json& j, const std::optional<LightPatterns>& pattern)
	{
		j["light_pattern"] = pattern.has_value() ? nlohmann::json(std::string{ magic_enum::enum_name(pattern.value()) }) : nlohmann::json(nullptr);
	}

	void WriteLightPattern(nlohmann::json& j, const AuxillaryDevice& device)
	{
		if (const auto pattern = device.AuxillaryTraits.TryGet(AuxillaryTraitsTypes::LightPatternTrait{}); pattern.has_value())
		{
			WriteLightPattern(j, pattern.value());
		}
	}

}
// namespace AqualinkAutomate::Kernel
