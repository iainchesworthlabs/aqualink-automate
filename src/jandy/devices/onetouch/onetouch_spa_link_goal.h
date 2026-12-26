#pragma once

#include <cstddef>
#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "devices/onetouch/onetouch_keypad.h"
#include "kernel/data_hub.h"

namespace AqualinkAutomate::Devices::OneTouch
{

	// The circular list of functions on the function page. A name can be in the list more than one time,
	// for example for three auxiliaries with the label "Swim Jet". The label of each of these has a
	// number: "Swim Jet (2)".
	class FunctionRing
	{
	public:
		FunctionRing() = default;

		// `names` is one full circle in the order of the Down key, from any entry.
		static FunctionRing FromCircle(std::vector<std::string> names);

		// `labels` is the result of Labels() from an earlier read.
		static FunctionRing FromLabels(std::vector<std::string> labels);

		std::size_t Size() const { return m_Names.size(); }
		const std::string& Name(std::size_t index) const { return m_Names[index]; }
		const std::vector<std::string>& Labels() const { return m_Labels; }

		std::optional<std::size_t> Find(std::string_view label) const;
		std::vector<std::size_t> WithName(std::string_view name) const;

		// The entry from which the list has these names, or nullopt if no entry or more than one agrees.
		std::optional<std::size_t> FindSequence(const std::vector<std::string>& names) const;

	private:
		std::vector<std::string> m_Names;
		std::vector<std::string> m_Labels;
	};

	// Read or change the functions of the Spa Link buttons: System Setup, Spa Link, the page with the
	// number of Spa Links, the list of buttons, and the function page of a button. The result is in
	// DataHub::SpaLink.
	//
	// The training emulator (Rev T.0.1) shows all these pages, and recordings of a real panel show all
	// but the function page. That page is a list on lines 3 to 9 that scrolls under the cursor. Select
	// saves the function at the cursor, and Back does not save. The page always opens at the start of
	// the list, so it does not tell which one of two equal names a button has.
	class SpaLinkGoal : public IKeypadGoal
	{
	public:
		// Without changes, the goal reads the buttons and the list of functions. With changes, that
		// list must be in DataHub::SpaLink, and each function must be in it.
		explicit SpaLinkGoal(std::shared_ptr<Kernel::DataHub> data_hub, std::map<std::uint8_t, std::string> changes = {});
		~SpaLinkGoal() override;

		SpaLinkGoal(const SpaLinkGoal&) = delete;
		SpaLinkGoal& operator=(const SpaLinkGoal&) = delete;

		GoalStatus Step(KeypadContext& ctx) override;
		std::string_view Description() const override { return m_Desc; }

	private:
		enum class Phase
		{
			ToSystemSetup,    // the Navigator goes to the System Setup menu
			OpenSpaLink,      // cursor to "Spa Link", then Select
			PassCountPage,    // Select without an arrow key, so that the number of Spa Links stays
			ReadList,         // Down until each button was on the screen
			OpenButton,       // cursor to the button, then Select
			ReadFunctions,    // Down through all functions, two times
			GoToFunction,     // cursor to the function, then Select
			ClosePage,        // wait for the list of buttons, and compare its row
			Leave             // Back to System Setup
		};

		static constexpr std::uint32_t STEP_LIMIT{ 3000 };
		static constexpr std::uint32_t SETTLED_AFTER_CHANGE{ 2 };   // polls without a change, when the key had an effect
		static constexpr std::uint32_t SETTLED_NO_CHANGE{ 5 };      // polls without a change, when it had none
		static constexpr std::uint32_t WAIT_LIMIT{ 60 };            // polls for a page to open
		static constexpr std::uint32_t KEY_LIMIT{ 40 };             // arrow keys to find a row
		static constexpr std::size_t MINIMUM_CIRCLE{ 8 };
		static constexpr std::size_t MAXIMUM_CIRCLE{ 100 };
		static constexpr std::uint8_t FIRST_LINE{ 3 };              // of the names on the function page
		static constexpr std::uint8_t LAST_LINE{ 9 };

		// nullopt = continue.
		std::optional<GoalStatus> StepPhase(KeypadContext& ctx);
		std::optional<GoalStatus> GoToSystemSetup(KeypadContext& ctx);
		std::optional<GoalStatus> OpenSpaLink(KeypadContext& ctx);
		std::optional<GoalStatus> PassCountPage(KeypadContext& ctx);
		std::optional<GoalStatus> ReadList(KeypadContext& ctx);
		std::optional<GoalStatus> OpenButton(KeypadContext& ctx);
		std::optional<GoalStatus> ReadFunctions(KeypadContext& ctx);
		std::optional<GoalStatus> GoToFunction(KeypadContext& ctx);
		std::optional<GoalStatus> ClosePage(KeypadContext& ctx);
		std::optional<GoalStatus> Leave(KeypadContext& ctx);

		// True when the panel has sent all that the last key changed.
		bool IsSettled(const KeypadContext& ctx);
		void Press(KeypadContext& ctx, Navigation::NavKeyCommand key);
		void Enter(Phase phase);
		std::optional<GoalStatus> Wait(const KeypadContext& ctx, std::string_view what);
		GoalStatus Fail(const KeypadContext& ctx, std::string_view reason) const;

		void NoteButtons(const KeypadContext& ctx);
		bool IsFunctionPage(const KeypadContext& ctx) const;
		Kernel::SpaLink& State() const { return m_DataHub->SpaLink; }

		std::shared_ptr<Kernel::DataHub> m_DataHub;
		std::map<std::uint8_t, std::string> m_Changes;
		std::string m_Desc;
		FunctionRing m_Ring;

		Phase m_Phase{ Phase::ToSystemSetup };
		bool m_Started{ false };
		bool m_Finished{ false };
		std::uint32_t m_StepCount{ 0 };
		std::uint32_t m_WaitCount{ 0 };
		std::uint32_t m_KeyCount{ 0 };

		// The screen at the last poll.
		std::string m_LastScreen;
		std::uint32_t m_QuietPolls{ 0 };
		bool m_ChangedSinceKey{ false };

		std::map<std::uint8_t, std::string> m_Rows;   // the list of buttons, as this goal saw it
		std::vector<std::uint8_t> m_ButtonsToOpen;    // the first entry is the one in progress
		std::vector<std::string> m_Circle;
	};

}
// namespace AqualinkAutomate::Devices::OneTouch
