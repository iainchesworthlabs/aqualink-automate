#pragma once

#include <chrono>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

#include "devices/onetouch/onetouch_keypad.h"
#include "kernel/auxillary_devices/light_description.h"
#include "navigation/menu_model.h"
#include "scheduling/controller_schedule.h"

namespace AqualinkAutomate::Devices::OneTouch
{

	// Toggle a single pool device (DeviceActuator): drive the Navigator to the Equipment ON/OFF
	// page, find the row whose label matches the target, and Select it in place. The select_target
	// is the Equipment ON/OFF page itself because an in-place toggle keeps us on that page (the row
	// re-renders) rather than transitioning elsewhere.
	class ToggleGoal : public IKeypadGoal
	{
	public:
		// `want_on` is the state an explicit On/Off asks for; without it the row is simply toggled.
		explicit ToggleGoal(std::string label, std::optional<bool> want_on = std::nullopt);

		GoalStatus Step(KeypadContext& ctx) override;
		std::string_view Description() const override { return m_Desc; }

	private:
		// Frame backstop so a mis-detected page can never wedge NormalOperation (the Navigator's
		// own timeouts normally drive it to Failed first).
		static constexpr uint32_t STEP_LIMIT{ 500 };

		// How long to wait for a row that shows a change in progress ("***") to settle.
		static constexpr uint32_t ROW_SETTLE_LIMIT{ 100 };

		GoalStatus SelectIfStateDiffers(KeypadContext& ctx);
		bool ShowsNameMoreThanOnce(const Utility::ScreenDataPage& page) const;

		std::string m_Label;
		std::string m_Desc;
		std::optional<bool> m_WantOn;
		bool m_Started{ false };
		bool m_Pressed{ false };
		uint32_t m_StepCount{ 0 };
		uint32_t m_RowSettleCount{ 0 };
	};

	// Select a pattern of the laminar jets. Select on the row of the jets opens the page with the
	// patterns only while they are off, and switches them on at the same time. If they are on, Select
	// switches them off after 5 seconds, and the goal then starts again. A second Select in that time
	// did nothing in the emulator, although the panel asks for it.
	class LaminarPatternGoal : public IKeypadGoal
	{
	public:
		explicit LaminarPatternGoal(Kernel::LightPatterns pattern);

		GoalStatus Step(KeypadContext& ctx) override;
		std::string_view Description() const override { return m_Desc; }

		// The panel has a laminar controller only if an auxiliary has this label.
		static constexpr std::string_view AUX_LABEL{ "Laminar Plsr" };

	private:
		enum class Phase
		{
			Opening,      // Navigator positioning the cursor on the row, then Select
			SwitchingOff, // the jets were on; wait until the row shows OFF
			Choosing,     // the page with the patterns
			Saved         // the pattern is sent; wait until the panel closes the page
		};

		static constexpr uint32_t STEP_LIMIT{ 500 };
		static constexpr uint32_t WAIT_LIMIT{ 100 };        // for the row or the page
		static constexpr uint32_t SAVED_STEP_LIMIT{ 40 };   // the panel shows "Please wait" for 5 s

		GoalStatus Open(KeypadContext& ctx);
		GoalStatus Choose(KeypadContext& ctx);

		Kernel::LightPatterns m_Pattern;
		std::string m_Desc;
		Phase m_Phase{ Phase::Opening };
		bool m_Started{ false };
		bool m_WasOn{ false };
		bool m_PageSeen{ false };
		uint32_t m_StepCount{ 0 };
		uint32_t m_WaitCount{ 0 };
	};

	// On-screen VALUE EDITOR (SetpointController + chlorinator %): the Navigator positions the
	// cursor on the goal's value row (no Select), then this goal drives the in-place editor
	// directly - Select to begin, arrow keys to step the displayed value toward the target, Select
	// to commit. Used for heater setpoints (Set Temperature, 1-degree steps) and chlorinator %
	// (Set AquaPure, 5% steps) alike - only the page/row/target/units differ.
	class ValueEditGoal : public IKeypadGoal
	{
	public:
		// `is_exact` is false if the target is only the nearest value that the panel accepts. The panel
		// then never shows the requested value, so the goal does not report it as shown.
		ValueEditGoal(Navigation::PageId page, uint8_t line, std::string label, int target, std::string desc, bool is_exact = true);

		GoalStatus Step(KeypadContext& ctx) override;
		std::string_view Description() const override { return m_Desc; }

	private:
		enum class Phase
		{
			Navigating,   // Navigator positioning the cursor on the value row
			BeginEdit,    // Select pressed to enter the in-place value editor
			Stepping,     // arrow keys stepping the displayed value toward the target
			Commit,       // Select pressed again to commit the value and leave the editor
			Saved         // waiting until the panel shows the page again with the saved value
		};

		static constexpr uint32_t STEP_LIMIT{ 500 };

		// Status cycles to wait for the page after the commit. A panel took about 4 (1 s).
		static constexpr uint32_t SAVED_STEP_LIMIT{ 20 };

		// Has the panel closed its editor? If so, `ctx` receives the result.
		std::optional<int> ShownValue(const KeypadContext& ctx) const;
		bool EditorClosed(KeypadContext& ctx) const;

		// True while the page the edit started on is up and the value row still has its label.
		bool OnValueRow(const KeypadContext& ctx) const;

		std::string m_PageTitle;   // top line of the page when the cursor reached the row
		Navigation::PageId m_Page;
		uint8_t m_Line;         // row index of the value (cursor target + value read-back)
		std::string m_Label;    // row label for content-based cursor positioning
		int m_Target;           // target value in the on-screen units
		std::string m_Desc;
		bool m_IsExact{ true };
		Phase m_Phase{ Phase::Navigating };
		bool m_Started{ false };
		bool m_EditorSeen{ false };   // the panel removed the cursor, which it does only in the editor
		uint32_t m_StepCount{ 0 };
	};

	// Set the date and time of the panel on the Set Time page. The page opens as an editor with five
	// fields: month, day, year, hour (with AM or PM) and minute. The panel highlights the characters
	// of the field that the arrow keys change, and Select goes to the next one. The goal presses a key
	// only when the highlight is on the field that it expects. In all other cases it leaves with Back.
	class SetClockGoal : public IKeypadGoal
	{
	public:
		using LocalMinute = std::chrono::local_time<std::chrono::minutes>;

		// `time_now` gives the time to set. The goal asks again at each step, because time continues.
		explicit SetClockGoal(std::function<std::optional<LocalMinute>()> time_now);

		GoalStatus Step(KeypadContext& ctx) override;
		std::string_view Description() const override { return "set the panel clock"; }

	private:
		enum class Phase
		{
			Navigating,   // Navigator driving to the Set Time page
			Editing,      // stepping the fields
			Leaving       // the last Select is sent; wait until the panel closes the page
		};

		static constexpr uint32_t STEP_LIMIT{ 500 };
		static constexpr uint32_t WAIT_LIMIT{ 10 };         // polls without the expected field
		static constexpr uint32_t REPEAT_KEY_AFTER{ 3 };    // polls without a change before the same key again
		static constexpr uint32_t FIELD_KEY_LIMIT{ 60 };
		static constexpr int FIELD_COUNT{ 5 };

		GoalStatus Navigate(KeypadContext& ctx);
		GoalStatus Edit(KeypadContext& ctx);
		GoalStatus WaitOrAbandon(KeypadContext& ctx);
		GoalStatus Abandon(KeypadContext& ctx, std::string_view reason) const;

		std::function<std::optional<LocalMinute>()> m_TimeNow;
		Phase m_Phase{ Phase::Navigating };
		bool m_Started{ false };
		int m_Field{ 0 };                      // the field to set now, 0 = month
		std::optional<int> m_ValueAtLastKey;   // what the field showed when an arrow key was sent
		uint32_t m_StepCount{ 0 };
		uint32_t m_WaitCount{ 0 };
		uint32_t m_FieldKeys{ 0 };
	};

	// Chlorinator BOOST start/stop (ChlorinatorController) via the Boost Pool page: Select on the
	// idle "Operate at 100%" page starts it; on a running page, navigate to the "Stop" item and
	// Select. The page state ("Time Remaining" vs "Operate ... at 100%") decides whether an action
	// is actually needed.
	class BoostGoal : public IKeypadGoal
	{
	public:
		explicit BoostGoal(bool start);

		GoalStatus Step(KeypadContext& ctx) override;
		std::string_view Description() const override { return m_Desc; }

	private:
		enum class Phase
		{
			Navigating,   // Navigator driving to the Boost Pool page
			Acting,       // walking the cursor to the Stop item and Selecting (stop path)
			Settle        // the start Select has been queued; one-shot, done
		};

		static constexpr uint32_t STEP_LIMIT{ 500 };

		// The Boost Pool page shows "Time Remaining" while a boost is running.
		static bool BoostIsRunning(const KeypadContext& ctx);
		// Per-phase handlers: nullopt = keep running (fall through to GoalStatus::Running).
		std::optional<GoalStatus> HandleNavigating(KeypadContext& ctx);

		bool m_Start;   // true = start boost, false = stop
		std::string m_Desc;
		Phase m_Phase{ Phase::Navigating };
		bool m_Started{ false };
		uint32_t m_StepCount{ 0 };
	};

	// SPA-SWITCH ASSIGNMENT edit (SpaSwitchConfigurator): walk the Spa Switch config menu (System
	// Setup -> Spa Switch -> the number-of-switches page -> Button Setup list -> the "S:B" row ->
	// the function picker) and cycle the picker until it shows the target function, then Select. The
	// goal is done when the row of the button shows the function.
	// Screen-driven after System Setup because the number-of-switches page must be passed with a
	// bare Select (no cursor move) so the switch count is preserved.
	class SpaSwitchGoal : public IKeypadGoal
	{
	public:
		SpaSwitchGoal(uint8_t switch_number, uint8_t button_number, std::string function);

		GoalStatus Step(KeypadContext& ctx) override;
		std::string_view Description() const override { return m_Desc; }

	private:
		enum class Phase
		{
			ToSystemSetup,    // Navigator drives to the System Setup menu
			SelectSpaSwitch,  // cursor to the "Spa Switch" item, then Select -> number page
			PassNumberPage,   // bare Select on the number-of-switches page -> Button Setup list
			ToRow,            // cursor to the "S:B" row, then Select -> function picker
			CyclePicker,      // LineUp-cycle the picker until it shows the target function
			Commit,           // Select to write the function and leave the picker
			Verify            // back on the Button Setup list: the row must show the function
		};

		static constexpr uint32_t STEP_LIMIT{ 800 };   // menu walk + up to a full picker cycle
		static constexpr uint32_t MAX_SCROLL{ 40 };
		static constexpr uint8_t PICKER_FUNCTION_LINE{ 3 };
		static constexpr uint32_t PICKER_KEY_LIMIT{ 64 };      // more than the functions of the largest panel
		static constexpr uint32_t REPEAT_KEY_AFTER{ 3 };       // polls without a change before the next key
		static constexpr uint32_t VERIFY_LIMIT{ 40 };          // polls to wait for the row after the save

		// Per-phase handlers: nullopt = keep running (fall through to GoalStatus::Running).
		std::optional<GoalStatus> HandleToSystemSetup(KeypadContext& ctx);
		std::optional<GoalStatus> HandleSelectSpaSwitch(KeypadContext& ctx);
		std::optional<GoalStatus> HandlePassNumberPage(KeypadContext& ctx);
		std::optional<GoalStatus> HandleToRow(KeypadContext& ctx);
		std::optional<GoalStatus> HandleCyclePicker(KeypadContext& ctx);
		std::optional<GoalStatus> HandleVerify(const KeypadContext& ctx);

		// True while this button's function picker is on the screen.
		bool OnPicker(const KeypadContext& ctx) const;

		uint8_t m_SwitchNumber;
		uint8_t m_ButtonNumber;
		std::string m_Function;   // target function name (as the controller's picker lists it)
		std::string m_RowTag;     // "<switch>:<button>" -- the Button Setup row label
		std::string m_Desc;
		Phase m_Phase{ Phase::ToSystemSetup };
		bool m_Started{ false };
		uint32_t m_StepCount{ 0 };
		uint32_t m_CursorStuck{ 0 };
		std::optional<std::string> m_FunctionAtLastKey;   // what the picker showed when a key was sent
		uint32_t m_PickerKeys{ 0 };
		uint32_t m_WaitCount{ 0 };
	};

	// Which controller-schedule write a ScheduleWriteGoal performs.
	enum class ScheduleWriteOp
	{
		Create,   // add a new program on an equipment (Add Program -> editor)
		Delete,   // remove an equipment's program (Delete Program row -> immediate, no confirm)
		Edit,     // change an equipment's program (Change Program -> editor, pre-filled)
	};

	// Controller-schedule WRITE (ControllerScheduleWriter): walk the Program menu to the target
	// equipment's detail page, then drive the Add/Change editor (closed-loop field stepping, the
	// active field tracked by the phase progression since the editor has NO field cursor) or Select
	// the Delete row, and finally re-parse the returned detail page to Verify. Screen-driven after
	// the Program menu. RE'd from captures/onetouch_program.cap; see docs/onetouch_schedule_protocol.md.
	class ScheduleWriteGoal : public IKeypadGoal
	{
	public:
		// `existing` is the program Edit/Delete must find on screen before it changes anything; it is
		// unused by Create. `program` is what Create/Edit write (Delete ignores it).
		ScheduleWriteGoal(ScheduleWriteOp op, Scheduling::ControllerSchedule existing, Scheduling::ControllerSchedule program, std::string desc);

		GoalStatus Step(KeypadContext& ctx) override;
		std::string_view Description() const override { return m_Desc; }

	private:
		enum class Phase
		{
			ToProgramMenu,   // Navigator drives to the Program equipment-list page
			SelectEquipment, // scroll the list to the target equipment, cursor onto it, Select
			ChooseAction,    // on the detail page, cursor onto Add/Change and Select, or Delete row
			EnterEditor,     // wait for the editor to render, then begin field entry
			SetOnHour,       // closed-loop step the ON hour, Select to advance
			SetOnMinute,     // closed-loop step the ON minute, Select to advance
			SetOffHour,      // closed-loop step the OFF hour, Select to advance
			SetOffMinute,    // closed-loop step the OFF minute, Select to advance
			SetDays,         // step the days wheel, Select -> SAVES + returns to detail
			Verify,          // re-parse the returned detail page; confirm the program is present
			VerifyGone,      // (delete) confirm the detail page no longer shows the deleted program
		};

		static constexpr uint32_t STEP_LIMIT{ 900 };   // menu walk + list scroll + full field entry
		static constexpr uint32_t MAX_STEP{ 40 };      // per-field wheel-step / list-scroll bound
		// Frames a wrong equipment/program must persist before giving up (a page renders line by line).
		static constexpr uint32_t MISMATCH_LIMIT{ 10 };
		// Editor line layout (verified vs captures/onetouch_program.cap): title on 1, ON on 3, OFF
		// on 4, days on 5. Detail-page action rows: Add on 9, Delete on 10, Change on 11.
		static constexpr uint8_t TITLE_LINE{ 1 };
		static constexpr uint8_t ON_LINE{ 3 };
		static constexpr uint8_t OFF_LINE{ 4 };
		static constexpr uint8_t DAYS_LINE{ 5 };
		static constexpr uint8_t ADD_ROW{ 9 };
		static constexpr uint8_t DELETE_ROW{ 10 };
		static constexpr uint8_t CHANGE_ROW{ 11 };

		// True when the current page is the per-equipment Program detail page (vs the equipment LIST).
		bool OnDetailPage(const KeypadContext& ctx) const;
		// True when the current page is the Add/Change editor.
		bool OnEditorPage(const KeypadContext& ctx) const;
		// Read the on-screen ON/OFF time row into 24-hour (hour, minute); reuses the read-path parser.
		std::optional<std::pair<int, int>> DisplayedTime(const KeypadContext& ctx, uint8_t line) const;
		// Read the on-screen days row into a DayMask value; reuses the read-path parser.
		std::optional<uint8_t> DisplayedDays(const KeypadContext& ctx, uint8_t line) const;
		// Closed-loop hour/minute wheel steppers: nullopt = keep running, Failed = abandon.
		std::optional<GoalStatus> StepHour(KeypadContext& ctx, uint8_t line, int target_hour, Phase next);
		std::optional<GoalStatus> StepMinute(KeypadContext& ctx, uint8_t line, int target_minute, Phase next);

		// Per-phase handlers: nullopt = keep running (fall through to GoalStatus::Running).
		std::optional<GoalStatus> HandleToProgramMenu(KeypadContext& ctx);
		std::optional<GoalStatus> HandleSelectEquipment(KeypadContext& ctx);
		std::optional<GoalStatus> HandleChooseAction(KeypadContext& ctx);
		// Is the program on screen the one the caller asked to edit/delete?
		bool ShowsExistingProgram(const KeypadContext& ctx) const;
		std::optional<GoalStatus> HandleSetDays(KeypadContext& ctx);
		std::optional<GoalStatus> HandleVerify(KeypadContext& ctx);
		std::optional<GoalStatus> HandleVerifyGone(KeypadContext& ctx);

		ScheduleWriteOp m_Op;
		Scheduling::ControllerSchedule m_Existing;  // the program to locate (edit/delete)
		Scheduling::ControllerSchedule m_Program;   // the program to write (create/edit)
		std::string m_Desc;
		Phase m_Phase{ Phase::ToProgramMenu };
		bool m_Started{ false };
		uint32_t m_StepCount{ 0 };   // overall frame backstop
		uint32_t m_FieldStep{ 0 };   // per-field wheel-step / list-scroll bound
		uint32_t m_MismatchFrames{ 0 };   // consecutive frames showing the wrong equipment/program
		int m_ProgramCount{ 0 };          // "of M" on the detail page when Delete was pressed
	};

}
// namespace AqualinkAutomate::Devices::OneTouch
