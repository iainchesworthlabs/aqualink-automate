#pragma once

#include <cstdint>
#include <string>

namespace AqualinkAutomate::Kernel
{

	// A OneTouch button of the panel: one button that sets a number of devices ("Spa Mode",
	// "Clean Mode", or one that the owner made).
	struct OneTouchButton
	{
		uint8_t Id{ 0 };
		std::string Label;
		bool IsOn{ false };

		bool operator==(const OneTouchButton&) const = default;
	};

}
// namespace AqualinkAutomate::Kernel
