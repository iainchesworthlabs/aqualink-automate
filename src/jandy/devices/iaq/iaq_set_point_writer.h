#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

#include "devices/capabilities/actuation_types.h"
#include "kernel/panel_set_point.h"

namespace AqualinkAutomate::Devices { class JandyDeviceType; }

namespace AqualinkAutomate::Devices::IAQ
{
	class PageModel;
	class ICommandSink;

	// The page with the freeze protection set point.
	inline constexpr uint8_t FREEZE_PROTECTION_PAGE_ID{ 0x11 };

	// The page with the two set points of a panel with one body of water.
	inline constexpr uint8_t ONE_BODY_SET_POINTS_PAGE_ID{ 0x39 };

	// The value in the button for the second set point, such as "Temp2?60". None for other buttons.
	std::optional<int> SecondPoolDegrees(std::string_view button_name);

	// Changes a temperature in the settings of the panel through the pages of the AqualinkTouch:
	//
	//     freeze protection:   Home, 02 Menu, 15 System Setup (0x14), "Freeze Protection" (0x11), 80
	//     second pool:         Home, 02 Menu, 14 Set Temp (0x39), "Temp2", 80
	//
	// The panel asks for the value after key 80. The menu page shows no buttons, so its two keys are
	// fixed, and the writer goes on only if the expected page opens. It finds all other buttons by
	// their names.
	//
	// The panel ignores a value that it does not accept, and the freeze page does not show the new
	// value. So the writer opens that page again and reads it. The page for "Temp2" shows the new value
	// by itself.
	//
	// The pages come from the training emulator of the manufacturer (RS-8 Combo and RS-8 Only, T.0.1).
	class SetPointWriter
	{
	public:
		Capabilities::ActuationResult Queue(Kernel::PanelSetPoint set_point, uint8_t degrees, bool can_transmit, bool channel_busy, const JandyDeviceType& device_id);

		bool HasPendingGoal() const { return m_Goal.has_value(); }

		// Did the panel show the requested value? Ask this in ICommandSink::GoalFinished.
		bool ValueShown() const { return m_ValueShown; }

		void Cancel(ICommandSink& sink, const JandyDeviceType& device_id);

		// Send at most one key in this poll. `first_line` is the first text line of the page, which has
		// the value.
		void ProcessStep(const PageModel& page, const std::string& first_line, ICommandSink& sink, const JandyDeviceType& device_id);

	private:
		enum class Phase
		{
			Navigate,
			Submit,       // the field is selected
			Submitted,    // wait until the panel has the value, then look at the result
			ReturnHome
		};

		struct Goal
		{
			Kernel::PanelSetPoint set_point{ Kernel::PanelSetPoint::FreezeProtection };
			uint8_t degrees{ 0 };
			std::string description;
		};

		bool IsFreeze() const { return Kernel::PanelSetPoint::FreezeProtection == m_Goal->set_point; }

		void StepNavigate(const PageModel& page, const std::string& first_line, ICommandSink& sink, const JandyDeviceType& device_id);
		void StepSubmit(const PageModel& page, ICommandSink& sink);
		void StepSubmitted(const PageModel& page, ICommandSink& sink);
		void OnValuePage(const PageModel& page, const std::string& first_line, ICommandSink& sink, const JandyDeviceType& device_id);

		// Send a key and wait for a new page, or for a button or text on this page.
		void Press(const PageModel& page, ICommandSink& sink, uint8_t key, bool opens_page);
		bool HasSettled(const PageModel& page, const ICommandSink& sink) const;

		// Go to the home page, then end the goal.
		void Leave(bool succeeded);
		void Finish(ICommandSink& sink, const JandyDeviceType& device_id);

		std::optional<Goal> m_Goal;
		Phase m_Phase{ Phase::Navigate };
		bool m_IsSubmitted{ false };
		bool m_Succeeded{ false };
		bool m_ValueShown{ false };
		bool m_OpensPage{ true };
		uint32_t m_PollCount{ 0 };
		uint32_t m_KeyCount{ 0 };
		uint32_t m_HomeCount{ 0 };
		uint32_t m_WaitCount{ 0 };       // the most polls to wait for the result of a key
		uint32_t m_PagesBefore{ 0 };
		uint32_t m_ButtonsBefore{ 0 };
	};

}
// namespace AqualinkAutomate::Devices::IAQ
