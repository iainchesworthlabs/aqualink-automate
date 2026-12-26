#pragma once

#include <cstdint>
#include <map>
#include <string>
#include <string_view>
#include <vector>

namespace AqualinkAutomate::Kernel
{

	// What the app knows about the buttons of the Spa Link remote. The panel keeps one list of
	// buttons, and the app sees it only while a OneTouch (real or emulated) shows that page.
	struct SpaLink
	{
		enum class Activities
		{
			Idle,      // the app did nothing yet
			Reading,
			Writing,
			Done,      // the last read or change is complete, and the panel showed the result
			Failed
		};

		static constexpr std::uint8_t BUTTON_COUNT{ 8 };

		Activities Activity{ Activities::Idle };

		// Button number to function, as the panel shows it. The panel shows only the name. If more than
		// one function has that name, the number is there only after the app changed the button.
		std::map<std::uint8_t, std::string> Buttons;

		// The functions that the panel offers, in its order. The panel can have the same name more
		// than one time. Each of these has its number, for example "Swim Jet (2)".
		std::vector<std::string> Functions;

		// The change in progress, or the change that failed.
		std::map<std::uint8_t, std::string> Requested;

		// A row of the button list. The row has only the name, so a known number stays.
		void SeeRow(std::uint8_t button, std::string_view name)
		{
			auto& function = Buttons[button];
			if (WithoutNumber(function) != name)
			{
				function = name;
			}
		}

		// "Swim Jet (2)" gives "Swim Jet".
		static std::string_view WithoutNumber(std::string_view function)
		{
			const auto open = function.rfind(" (");
			if ((std::string_view::npos == open) || ((function.size() - 1) != function.find_first_not_of("0123456789", open + 2)) || !function.ends_with(')'))
			{
				return function;
			}
			return function.substr(0, open);
		}
	};

}
// namespace AqualinkAutomate::Kernel
