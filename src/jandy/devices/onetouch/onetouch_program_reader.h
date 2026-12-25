#pragma once

#include <cstdint>
#include <functional>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <vector>

#include "devices/onetouch/onetouch_keypad.h"
#include "scheduling/controller_schedule.h"

namespace AqualinkAutomate::Devices::OneTouch
{

	// The Program menu's equipment list occupies these rows; the row above holds the program group.
	inline constexpr uint8_t PROGRAM_LIST_GROUP_ROW{ 1 };
	inline constexpr uint8_t PROGRAM_LIST_FIRST_ROW{ 2 };
	inline constexpr uint8_t PROGRAM_LIST_LAST_ROW{ 10 };

	// Is this the Program menu's equipment list (not an equipment's program page, whose first line
	// is the equipment name, and not the Program Group page)?
	bool IsProgramListPage(const Utility::ScreenDataPage& page);

	// The program group named on the equipment list, without the "Group" prefix ("Group A" -> "A").
	std::string ProgramListGroup(const Utility::ScreenDataPage& page);

	// What a walk through the whole equipment list found.
	struct ProgramList
	{
		std::vector<Scheduling::ControllerSchedule> programs;   // in list order; id, name and group are not set
		std::string group;

		// Programs the panel holds but did not show. The key that pages between two programs of one
		// equipment has not been recorded, so only the first one is read.
		int unread{ 0 };

		// Names that the list shows more than once, so that a name does not identify the equipment.
		std::set<std::string, std::less<>> duplicate_targets;
	};

	// Read every program (read-only): open each entry of the equipment list in turn and go back.
	// It presses only Select on a list entry, Back, and the line keys, so it changes nothing.
	// See docs/onetouch_schedule_protocol.md.
	class ProgramReadGoal : public IKeypadGoal
	{
	public:
		explicit ProgramReadGoal(std::function<void(const ProgramList&)> on_complete);

		GoalStatus Step(KeypadContext& ctx) override;
		std::string_view Description() const override { return "read controller programs"; }

	private:
		enum class Phase
		{
			ToMenu,       // enter from the menu, which always opens the list at its first entry
			ToList,
			OpenEntry,    // on a list entry: Select it, or finish if the list has started again
			ReadProgram,  // wait for the entry's program page, record it, Back
			BackOnList,   // wait for the list, then move to the next entry
			NextEntry     // wait for the cursor or the list to move
		};

		static constexpr uint32_t STEP_LIMIT{ 1500 };
		static constexpr std::size_t MAX_ENTRIES{ 64 };
		static constexpr uint32_t REPEAT_KEY_AFTER{ 4 };   // polls without a reaction before a key is repeated
		static constexpr uint32_t MAX_REPEATS{ 3 };

		GoalStatus Navigate(KeypadContext& ctx, Navigation::PageId destination, Phase next);
		GoalStatus OpenEntry(KeypadContext& ctx);
		GoalStatus ReadProgram(KeypadContext& ctx);
		GoalStatus BackOnList(KeypadContext& ctx);
		GoalStatus NextEntry(KeypadContext& ctx);

		void Press(KeypadContext& ctx, Navigation::NavKeyCommand key, Phase next);

		// No reaction to the last key yet: wait, repeat it now and then (a key can be lost on the
		// bus), and return false once that has not helped.
		bool KeepWaiting(KeypadContext& ctx, bool may_repeat);

		GoalStatus Complete();

		static std::string Label(const KeypadContext& ctx);
		static std::vector<std::string> Rows(const KeypadContext& ctx);

		std::function<void(const ProgramList&)> m_OnComplete;
		Phase m_Phase{ Phase::ToMenu };
		bool m_Navigating{ false };
		uint32_t m_StepCount{ 0 };
		uint32_t m_WaitCount{ 0 };
		uint32_t m_RepeatCount{ 0 };
		std::optional<Navigation::NavKeyCommand> m_LastKey;

		std::vector<std::string> m_Visited;   // entry names, in list order
		uint8_t m_Row{ 0 };                   // cursor row and list text of the current entry
		std::vector<std::string> m_Rows;
		ProgramList m_Result;
	};

}
// namespace AqualinkAutomate::Devices::OneTouch
