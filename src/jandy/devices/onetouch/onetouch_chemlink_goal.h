#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

#include "devices/onetouch/onetouch_keypad.h"
#include "kernel/chemistry_controller_change.h"

namespace AqualinkAutomate::Devices::OneTouch
{

	// Change settings of a ChemLink: System Setup, ChemLink, then the page "ORP Setup" or "PH  Setup". On
	// these pages, Select starts the change of a row, the arrow keys change its value, and a second Select
	// saves it. Then the panel sends all the settings of the page to the ChemLink. Back in place of the
	// second Select keeps the old value. The pages are from the training emulator (Rev T.0.1), see
	// docs/alwin32/aquatemp-wtrmatic.md.
	//
	// The same menus have the manual feed, the level switch and the pH calibration. So the goal presses
	// Select only if the cursor is on a row that it knows, on the correct page.
	class ChemlinkGoal : public IKeypadGoal
	{
	public:
		explicit ChemlinkGoal(Kernel::ChemistryControllerChange change);

		GoalStatus Step(KeypadContext& ctx) override;
		std::string_view Description() const override { return m_Desc; }

	private:
		enum class Phase
		{
			ToSystemSetup,   // the Navigator goes to the System Setup menu
			OpenChemlink,    // cursor to "ChemLink", then Select
			OpenPart,        // cursor to "ORP Setup" or "PH  Setup", then Select
			SelectRow,       // cursor to the row of the setting, then Select
			ChangeValue,     // arrow keys until the row shows the new value, then Select
			CheckSaved,      // the row must show the new value outside of the editor
			Leave            // Back to System Setup
		};

		static constexpr std::uint32_t STEP_LIMIT{ 3000 };
		static constexpr std::uint32_t SETTLED_AFTER_CHANGE{ 2 };   // polls without a change, when the key had an effect
		static constexpr std::uint32_t SETTLED_NO_CHANGE{ 5 };      // polls without a change, when it had none
		static constexpr std::uint32_t WAIT_LIMIT{ 60 };            // polls for a page or a value
		static constexpr std::uint32_t ROW_KEY_LIMIT{ 40 };         // arrow keys to find a row
		static constexpr std::uint32_t VALUE_KEY_LIMIT{ 120 };      // arrow keys to find a value

		void StepPhase(KeypadContext& ctx);
		void GoToSystemSetup(KeypadContext& ctx);
		void SelectMenuRow(KeypadContext& ctx, std::string_view title, std::string_view row, Phase next);
		void SelectRow(KeypadContext& ctx);
		void ChangeValue(KeypadContext& ctx);
		void CheckSaved(KeypadContext& ctx);
		void Leave(KeypadContext& ctx);

		// Moves the cursor to the row, and is true if it is there.
		bool IsCursorOn(KeypadContext& ctx, std::optional<std::uint8_t> line, std::string_view name);

		// True when the panel has sent all that the last key changed.
		bool IsSettled(const KeypadContext& ctx);
		void Press(KeypadContext& ctx, Navigation::NavKeyCommand key);
		void Enter(Phase phase);
		void Wait(const KeypadContext& ctx, std::string_view what);

		// Leaves the menus without saving, and then ends the goal as failed.
		void Fail(const KeypadContext& ctx, std::string_view reason);

		Kernel::ChemistrySettingIds Id() const { return m_Remaining.begin()->first; }
		int Target() const { return m_Remaining.begin()->second; }

		Kernel::ChemistryControllerChange m_Remaining;   // the first entry is the one in progress
		std::string m_Desc;

		Phase m_Phase{ Phase::ToSystemSetup };
		bool m_Started{ false };
		bool m_Failed{ false };
		bool m_Saved{ false };                    // the goal saved a value, so the panel writes to the ChemLink
		std::optional<GoalStatus> m_Result;
		std::uint32_t m_StepCount{ 0 };
		std::uint32_t m_WaitCount{ 0 };
		std::uint32_t m_KeyCount{ 0 };

		// The screen at the last poll.
		std::string m_LastScreen;
		std::uint32_t m_QuietPolls{ 0 };
		bool m_ChangedSinceKey{ false };
	};

}
// namespace AqualinkAutomate::Devices::OneTouch
