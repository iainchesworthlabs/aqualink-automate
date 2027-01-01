#pragma once

#include <cstdint>
#include <optional>

#include "kernel/temperature.h"

namespace AqualinkAutomate::Kernel
{

	class DataHub;

	// A temperature in the settings of the panel, other than the targets of the pool and the spa.
	enum class PanelSetPoint : std::uint8_t
	{
		FreezeProtection,   // the air temperature at which the panel starts the freeze protection
		SecondPool          // "Temp2" of a panel with one body of water, lower than its first set point
	};

	// The lowest and the highest value, in whole degrees of the unit of the panel.
	struct PanelSetPointRange
	{
		std::uint8_t lowest{ 0 };
		std::uint8_t highest{ 0 };

		constexpr bool Contains(std::uint8_t value) const { return (lowest <= value) && (value <= highest); }
	};

	// What the panel accepts now. Empty if it does not have the set point, or if the app does not know
	// the unit of the panel or a value that the range depends on.
	std::optional<PanelSetPointRange> RangeOf(PanelSetPoint set_point, const DataHub& data_hub);

	// A value in the unit of the panel, and back.
	Temperature FromPanelDegrees(const DataHub& data_hub, std::uint8_t degrees);
	std::uint8_t ToPanelDegrees(const DataHub& data_hub, const Temperature& temperature);

}
// namespace AqualinkAutomate::Kernel
