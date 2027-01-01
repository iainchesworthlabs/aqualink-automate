#include <array>
#include <format>
#include <source_location>
#include <utility>
#include <vector>

#include <magic_enum/magic_enum.hpp>

#include "logging/logging.h"
#include "devices/onetouch/onetouch_goals.h"
#include "devices/onetouch/onetouch_program_reader.h"
#include "devices/onetouch/onetouch_schedule_parser.h"
#include "devices/onetouch/onetouch_screen_reader.h"
#include "formatters/jandy_device_formatters.h"
#include "navigation/menu_model.h"
#include "profiling/factories/profiling_unit_factory.h"
#include "utility/case_insensitive_comparision.h"
#include "utility/spa_switch_assignment.h"
#include "utility/string_conversion/auxillary_state_string_converter.h"
#include "utility/string_manipulation.h"

using namespace AqualinkAutomate::Logging;

namespace AqualinkAutomate::Devices::OneTouch
{

	namespace
	{
		constexpr uint8_t ANY_KEY_LINE{ 10 };

		constexpr std::string_view LAMINAR_PAGE_TITLE{ "Laminar Light" };

		// The text of each pattern on the page of the panel, in the order of LightPatterns.
		constexpr std::array<std::string_view, magic_enum::enum_count<Kernel::LightPatterns>()> LAMINAR_ROWS
		{
			"OFF", "Timed Slow", "Timed Med", "Timed Fast", "Random Group", "Random Single", "Pattern Slow", "Pattern Fast"
		};

		// The state in a row of the Equipment ON/OFF page. Empty if the row is for other equipment:
		// the Navigator finds rows by prefix.
		std::optional<Kernel::AuxillaryStatuses> RowState(const KeypadContext& ctx, std::size_t line, std::string_view label)
		{
			const Utility::AuxillaryStateStringConverter row{ (line < ctx.page.Size()) ? LineText(ctx.page, line) : std::string{} };
			const bool is_row = row.Label().has_value() && row.State().has_value() && Utility::EqualsCaseInsensitive(row.Label().value(), label);
			return is_row ? std::optional{ row.State().value() } : std::nullopt;
		}

		std::optional<uint8_t> FindRow(const KeypadContext& ctx, const auto& matches)
		{
			for (std::size_t line = 0; line < ctx.page.Size(); ++line)
			{
				if (matches(line))
				{
					return static_cast<uint8_t>(line);
				}
			}
			return std::nullopt;
		}
	}
	// unnamed namespace

	ToggleGoal::ToggleGoal(std::string label, std::optional<bool> want_on) :
		m_Label(std::move(label)),
		m_Desc(want_on.has_value() ? std::format("turn {} '{}'", want_on.value() ? "on" : "off", m_Label) : std::format("toggle '{}'", m_Label)),
		m_WantOn(want_on)
	{
	}

	GoalStatus ToggleGoal::SelectIfStateDiffers(KeypadContext& ctx)
	{
		// Select is a pure toggle, so the row the panel shows NOW decides whether to press it. The
		// app's own record can be missing or old: a heater turned on at the panel, for example.
		//
		// The label is checked too: rows are found by prefix, so "Spa" can land on "Spa Heat".
		const Utility::AuxillaryStateStringConverter row{ (ctx.highlighted_line < ctx.page.Size())
			? Utility::TrimWhitespace(ctx.page[ctx.highlighted_line].Text)
			: std::string{} };

		if (!row.Label().has_value() || !row.State().has_value() || !Utility::EqualsCaseInsensitive(row.Label().value(), m_Label))
		{
			LogWarning(Channel::Devices, std::format("OneTouch ({}): Cannot read the state of '{}' on the panel - not pressing Select", ctx.DeviceId(), m_Label));
			return GoalStatus::Failed;
		}

		const auto state = row.State().value();
		if (Kernel::AuxillaryStatuses::Pending == state)
		{
			if (++m_RowSettleCount > ROW_SETTLE_LIMIT)
			{
				if (!m_WantOn.value())
				{
					// The panel turns it off after a delay, for example to let a heater cool down.
					// One more press could cancel that.
					LogInfo(Channel::Devices, std::format("OneTouch ({}): The panel already changes '{}' - not pressing Select", ctx.DeviceId(), m_Label));
					return GoalStatus::Done;
				}
				LogWarning(Channel::Devices, std::format("OneTouch ({}): '{}' did not settle - not pressing Select", ctx.DeviceId(), m_Label));
				return GoalStatus::Failed;
			}
			return GoalStatus::Running;
		}

		if ((Kernel::AuxillaryStatuses::Off != state) == m_WantOn.value())
		{
			LogInfo(Channel::Devices, std::format("OneTouch ({}): The panel already shows '{}' as {} - nothing to do", ctx.DeviceId(), m_Label, magic_enum::enum_name(state)));
			return GoalStatus::Done;
		}

		ctx.Emit(Navigation::NavKeyCommand::Select);
		m_Pressed = true;
		return GoalStatus::Running;
	}

	bool ToggleGoal::ShowsNameMoreThanOnce(const Utility::ScreenDataPage& page) const
	{
		int rows{ 0 };
		for (std::size_t line = 0; line < page.Size(); ++line)
		{
			const Utility::AuxillaryStateStringConverter row{ Utility::TrimWhitespace(page[line].Text) };
			if (row.Label().has_value() && row.State().has_value() && Utility::EqualsCaseInsensitive(row.Label().value(), m_Label)) { ++rows; }
		}
		return rows > 1;
	}

	GoalStatus ToggleGoal::Step(KeypadContext& ctx)
	{
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("ToggleGoal::Step", std::source_location::current());

		if (m_Pressed)
		{
			return GoalStatus::Done;   // the one Select went out last cycle
		}

		if (ShowsNameMoreThanOnce(ctx.page))
		{
			LogWarning(Channel::Devices, std::format("OneTouch ({}): The panel lists more than one '{}' - not pressing Select", ctx.DeviceId(), m_Label));
			return GoalStatus::Failed;
		}

		// Kick off the navigation goal once: drive to the Equipment ON/OFF page and find the row whose
		// label matches the target device. A toggle Selects it straight away; an explicit On/Off stops
		// on the row so that its state can be read first.
		if (!m_Started)
		{
			LogInfo(Channel::Devices, std::format("OneTouch ({}): Beginning {} navigation", ctx.DeviceId(), m_Desc));
			ctx.navigator.NavigateToItem(Navigation::PageId::EquipmentOnOff, 0, m_Label,
				m_WantOn.has_value() ? Navigation::PageId::Unknown : Navigation::PageId::EquipmentOnOff);
			m_Started = true;
			m_StepCount = 0;
		}

		// Advance the navigator against the current screen and queue any key it asks for.
		if (auto nav_cmd = ctx.navigator.OnPageUpdate(ctx.page, ctx.highlighted_line); nav_cmd.has_value())
		{
			ctx.Emit(nav_cmd.value());
		}

		if (++m_StepCount > STEP_LIMIT)
		{
			LogWarning(Channel::Devices, std::format("OneTouch ({}): {} exceeded {} steps", ctx.DeviceId(), m_Desc, STEP_LIMIT));
			return GoalStatus::Failed;
		}

		if (m_WantOn.has_value() && ctx.navigator.IsComplete() && ctx.navigator.IsSuccess())
		{
			return SelectIfStateDiffers(ctx);
		}

		if (ctx.navigator.IsComplete())
		{
			return ctx.navigator.IsSuccess() ? GoalStatus::Done : GoalStatus::Failed;
		}

		return GoalStatus::Running;
	}

	LaminarPatternGoal::LaminarPatternGoal(Kernel::LightPatterns pattern) :
		m_Pattern(pattern),
		m_Desc(std::format("set the laminar pattern to {}", magic_enum::enum_name(pattern)))
	{
	}

	GoalStatus LaminarPatternGoal::Open(KeypadContext& ctx)
	{
		if (!m_Started)
		{
			ctx.navigator.NavigateToItem(Navigation::PageId::EquipmentOnOff, 0, std::string{ AUX_LABEL }, Navigation::PageId::Unknown);
			m_Started = true;
		}
		if (const auto nav_cmd = ctx.navigator.OnPageUpdate(ctx.page, ctx.highlighted_line); nav_cmd.has_value())
		{
			ctx.Emit(nav_cmd.value());
		}
		if (!ctx.navigator.IsComplete())
		{
			return GoalStatus::Running;
		}

		const auto state = ctx.navigator.IsSuccess() ? RowState(ctx, ctx.highlighted_line, AUX_LABEL) : std::nullopt;
		if (!state.has_value())
		{
			LogWarning(Channel::Devices, std::format("OneTouch ({}): Cannot read the state of '{}' on the panel - not pressing Select", ctx.DeviceId(), AUX_LABEL));
			return GoalStatus::Failed;
		}

		if (Kernel::AuxillaryStatuses::Pending == state)
		{
			return (++m_WaitCount > WAIT_LIMIT) ? GoalStatus::Failed : GoalStatus::Running;
		}

		const bool is_on = (Kernel::AuxillaryStatuses::Off != state);
		if (is_on && m_WasOn)
		{
			LogWarning(Channel::Devices, std::format("OneTouch ({}): '{}' is on again - the pattern stays as it is", ctx.DeviceId(), AUX_LABEL));
			return GoalStatus::Failed;
		}

		ctx.Emit(Navigation::NavKeyCommand::Select);
		m_WasOn = is_on;
		m_WaitCount = 0;
		m_Phase = is_on ? Phase::SwitchingOff : Phase::Choosing;
		return GoalStatus::Running;
	}

	GoalStatus LaminarPatternGoal::Choose(KeypadContext& ctx)
	{
		if (LAMINAR_PAGE_TITLE != LineText(ctx.page, 0))
		{
			// The panel closes the page after 15 seconds. The jets are then on with the previous pattern.
			if (m_PageSeen || (++m_WaitCount > WAIT_LIMIT))
			{
				LogWarning(Channel::Devices, std::format("OneTouch ({}): The page with the laminar patterns is not open - the pattern stays as it is", ctx.DeviceId()));
				return GoalStatus::Failed;
			}
			return GoalStatus::Running;
		}
		m_PageSeen = true;

		// The panel sends the highlight last, so wait for it: the page is then complete.
		const auto row = FindRow(ctx, [&](std::size_t line) { return LineText(ctx.page, line) == LAMINAR_ROWS.at(std::to_underlying(m_Pattern)); });
		if (!row.has_value() || (Navigation::Navigator::CURSOR_LINE_NONE == ctx.highlighted_line))
		{
			return GoalStatus::Running;
		}

		if (ctx.MoveCursorToward(row.value()))
		{
			ctx.Emit(Navigation::NavKeyCommand::Select);
			ctx.command_sent = true;
			m_StepCount = 0;
			m_Phase = Phase::Saved;
		}
		return GoalStatus::Running;
	}

	GoalStatus LaminarPatternGoal::Step(KeypadContext& ctx)
	{
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("LaminarPatternGoal::Step", std::source_location::current());

		if (++m_StepCount > STEP_LIMIT)
		{
			LogWarning(Channel::Devices, std::format("OneTouch ({}): {} exceeded {} steps", ctx.DeviceId(), m_Desc, STEP_LIMIT));
			return GoalStatus::Failed;
		}

		switch (m_Phase)
		{
		case Phase::Opening:
			return Open(ctx);

		case Phase::SwitchingOff:
			if (const auto row = FindRow(ctx, [&ctx](std::size_t line) { return Kernel::AuxillaryStatuses::Off == RowState(ctx, line, AUX_LABEL); }); row.has_value())
			{
				m_Started = false;
				m_WaitCount = 0;
				m_Phase = Phase::Opening;
				return GoalStatus::Running;
			}
			return (++m_WaitCount > WAIT_LIMIT) ? GoalStatus::Failed : GoalStatus::Running;

		case Phase::Choosing:
			return Choose(ctx);

		case Phase::Saved:
			return (FindRow(ctx, [&ctx](std::size_t line) { return RowState(ctx, line, AUX_LABEL).has_value(); }).has_value() || (m_StepCount >= SAVED_STEP_LIMIT))
				? GoalStatus::Done
				: GoalStatus::Running;
		}

		return GoalStatus::Running;
	}

	ValueEditGoal::ValueEditGoal(Navigation::PageId page, uint8_t line, std::string label, int target, std::string desc, bool is_exact) :
		m_Page(page),
		m_Line(line),
		m_Label(std::move(label)),
		m_Target(target),
		m_Desc(std::move(desc)),
		m_IsExact(is_exact)
	{
	}

	bool ValueEditGoal::OnValueRow(const KeypadContext& ctx) const
	{
		return (LineText(ctx.page, 0) == m_PageTitle) && RowHasLabel(ctx.page, m_Line, m_Label);
	}

	std::optional<int> ValueEditGoal::ShownValue(const KeypadContext& ctx) const
	{
		// The name of a row can have a number: "Temp2       60`F".
		const std::string text = LineText(ctx.page, m_Line);
		const auto name = text.find(m_Label);
		return FirstNumber((std::string::npos == name) ? std::string_view{ text } : std::string_view{ text }.substr(name + m_Label.size()));
	}

	bool ValueEditGoal::EditorClosed(KeypadContext& ctx) const
	{
		const auto title = LineText(ctx.page, 0);
		if (!title.empty() && (title != m_PageTitle))
		{
			return true;   // the panel went to another page, which does not show the value
		}

		// The panel clears the page and draws it again with the saved value. The cursor comes back to
		// the row last, so before that the row can still show the edit.
		if (!m_EditorSeen || !OnValueRow(ctx) || (ctx.highlighted_line != m_Line))
		{
			return false;
		}

		const auto shown = ShownValue(ctx);
		ctx.result_shown = m_IsExact && (shown == m_Target);
		return shown.has_value();
	}

	GoalStatus ValueEditGoal::Step(KeypadContext& ctx)
	{
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("ValueEditGoal::Step", std::source_location::current());

		// Frame backstop so a mis-detected page can never wedge NormalOperation (the Navigator's
		// own timeouts normally drive it to Failed first).
		if (m_Started)
		{
			++m_StepCount;
		}

		if (m_Started && (m_StepCount > STEP_LIMIT))
		{
			LogWarning(Channel::Devices, std::format("OneTouch ({}): {} edit exceeded {} steps - abandoning", ctx.DeviceId(), m_Desc, STEP_LIMIT));
			return GoalStatus::Failed;
		}

		switch (m_Phase)
		{
		case Phase::Navigating:
		{
			// Kick off navigation once: drive to the goal's page and position the cursor on the
			// value row. select_target is left Unknown so the Navigator stops AT the row (cursor
			// positioned) instead of pressing Select - the in-place value editor is driven here.
			if (!m_Started)
			{
				LogInfo(Channel::Devices, std::format("OneTouch ({}): Navigating to '{}' row for {}", ctx.DeviceId(), m_Label, m_Desc));
				ctx.navigator.NavigateToItem(m_Page, m_Line, m_Label, Navigation::PageId::Unknown);
				m_Started = true;
				m_StepCount = 0;
			}

			// A panel with one body of water first shows a note about its two set points.
			if (LineText(ctx.page, ANY_KEY_LINE) == "press ANY key")
			{
				ctx.Emit(Navigation::NavKeyCommand::LineDown);
				break;
			}

			if (auto nav_cmd = ctx.navigator.OnPageUpdate(ctx.page, ctx.highlighted_line); nav_cmd.has_value())
			{
				ctx.Emit(nav_cmd.value());
			}

			if (ctx.navigator.IsComplete())
			{
				if (ctx.navigator.IsSuccess())
				{
					LogInfo(Channel::Devices, std::format("OneTouch ({}): Cursor on '{}' row - entering value editor", ctx.DeviceId(), m_Label));
					m_PageTitle = LineText(ctx.page, 0);
					m_Phase = Phase::BeginEdit;
				}
				else
				{
					return GoalStatus::Failed;
				}
			}
			break;
		}

		case Phase::BeginEdit:
		{
			// The panel can change the page or move the cursor between two polls, for example when the
			// controller restarts. Select on another row could switch equipment, so wait for this one.
			if (!OnValueRow(ctx) || (ctx.highlighted_line != m_Line)) { break; }

			// Skip the edit entirely if the row already shows the target value (avoids a pointless
			// enter/exit-edit toggle). Wait if the value isn't readable yet.
			if (auto current = ShownValue(ctx); current.has_value() && (current.value() == m_Target))
			{
				LogInfo(Channel::Devices, std::format("OneTouch ({}): '{}' already at target {} - no edit required", ctx.DeviceId(), m_Label, m_Target));
				ctx.result_shown = m_IsExact;
				return GoalStatus::Done;
			}

			// Select on the highlighted row ENTERS the in-place value editor (verified vs hardware:
			// Select then arrows change the value).
			LogDebug(Channel::Devices, [&] { return std::format("OneTouch ({}): Select to begin editing '{}'", ctx.DeviceId(), m_Label); });
			ctx.Emit(Navigation::NavKeyCommand::Select);
			m_Phase = Phase::Stepping;
			break;
		}

		case Phase::Stepping:
		{
			if (!OnValueRow(ctx)) { break; }

			// In edit mode, step toward the target per status cycle: LineUp increments, LineDown
			// decrements (the device applies its own increment - 1 degree for setpoints, 5% for
			// chlorinator). If the value isn't parseable yet (page mid-render), wait for the next.
			auto current = ShownValue(ctx);
			if (!current.has_value())
			{
				LogTrace(Channel::Devices, [&] { return std::format("OneTouch ({}): '{}' value not yet readable - waiting", ctx.DeviceId(), m_Label); });
				break;
			}

			if (current.value() == m_Target)
			{
				LogInfo(Channel::Devices, std::format("OneTouch ({}): '{}' reached target {} - committing", ctx.DeviceId(), m_Label, m_Target));
				m_Phase = Phase::Commit;
				break;
			}

			ctx.Emit((current.value() < m_Target) ? Navigation::NavKeyCommand::LineUp : Navigation::NavKeyCommand::LineDown);
			LogTrace(Channel::Devices, [&] { return std::format("OneTouch ({}): Stepping '{}' {} -> {}", ctx.DeviceId(), m_Label, current.value(), m_Target); });
			break;
		}

		case Phase::Commit:
		{
			// Save only what the panel shows now: the page or the value can have changed since the
			// last poll.
			if (!OnValueRow(ctx)) { break; }
			m_EditorSeen = (Navigation::Navigator::CURSOR_LINE_NONE == ctx.highlighted_line);
			if (ShownValue(ctx) != m_Target)
			{
				m_Phase = Phase::Stepping;
				break;
			}

			// Press Select once to COMMIT the edited value and leave the editor (verified vs
			// hardware: each edit is bracketed Select...Select, NOT Back).
			LogDebug(Channel::Devices, [&] { return std::format("OneTouch ({}): Select to commit '{}'", ctx.DeviceId(), m_Label); });
			ctx.Emit(Navigation::NavKeyCommand::Select);
			ctx.command_sent = true;
			m_StepCount = 0;
			m_Phase = Phase::Saved;
			break;
		}

		case Phase::Saved:
		{
			// The value is saved or lost now, so the goal ends without a failure in all cases.
			if (EditorClosed(ctx) || (m_StepCount >= SAVED_STEP_LIMIT))
			{
				return GoalStatus::Done;
			}
			break;
		}
		}

		return GoalStatus::Running;
	}

	BoostGoal::BoostGoal(bool start) :
		m_Start(start),
		m_Desc(std::format("chlorinator boost {}", start ? "start" : "stop"))
	{
	}

	bool BoostGoal::BoostIsRunning(const KeypadContext& ctx)
	{
		// The Boost Pool page shows "Time Remaining" while a boost is running and "Operate ... at
		// 100%" when idle - used to decide whether an action is actually needed.
		for (std::size_t i = 0; i < ctx.page.Size(); ++i)
		{
			if (ctx.page[i].Text.contains("Time Remaining"))
			{
				return true;
			}
		}
		return false;
	}

	std::optional<GoalStatus> BoostGoal::HandleNavigating(KeypadContext& ctx)
	{
		// Drive to the Boost Pool page (no in-place Select yet - we decide the action from the
		// page state once there).
		if (!m_Started)
		{
			LogInfo(Channel::Devices, std::format("OneTouch ({}): Navigating to Boost Pool to {} boost", ctx.DeviceId(), m_Start ? "start" : "stop"));
			ctx.navigator.NavigateTo(Navigation::PageId::Boost);
			m_Started = true;
			m_StepCount = 0;
		}

		if (auto nav_cmd = ctx.navigator.OnPageUpdate(ctx.page, ctx.highlighted_line); nav_cmd.has_value())
		{
			ctx.Emit(nav_cmd.value());
		}

		if (ctx.navigator.IsComplete())
		{
			if (!ctx.navigator.IsSuccess())
			{
				return GoalStatus::Failed;
			}

			const bool running = BoostIsRunning(ctx);
			if (m_Start && running)
			{
				LogInfo(Channel::Devices, std::format("OneTouch ({}): boost already running - nothing to do", ctx.DeviceId()));
				return GoalStatus::Done;
			}
			else if (!m_Start && !running)
			{
				LogInfo(Channel::Devices, std::format("OneTouch ({}): boost already stopped - nothing to do", ctx.DeviceId()));
				return GoalStatus::Done;
			}
			else if (m_Start)
			{
				// Idle page ("Operate the chlorinator at 100%"): a single Select starts boost.
				LogDebug(Channel::Devices, [&] { return std::format("OneTouch ({}): Select to start boost", ctx.DeviceId()); });
				ctx.Emit(Navigation::NavKeyCommand::Select);
				m_Phase = Phase::Settle;
			}
			else
			{
				// Running page: navigate to the "Stop" submenu item and Select it in place.
				LogDebug(Channel::Devices, [&] { return std::format("OneTouch ({}): Navigating to 'Stop' to stop boost", ctx.DeviceId()); });
				ctx.navigator.NavigateToItem(Navigation::PageId::Boost, 0, "Stop", Navigation::PageId::Boost);
				m_Phase = Phase::Acting;
			}
		}
		return std::nullopt;
	}

	GoalStatus BoostGoal::Step(KeypadContext& ctx)
	{
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("BoostGoal::Step", std::source_location::current());

		if (m_Started)
		{
			++m_StepCount;
		}

		if (m_Started && (m_StepCount > STEP_LIMIT))
		{
			LogWarning(Channel::Devices, std::format("OneTouch ({}): {} exceeded {} steps - abandoning", ctx.DeviceId(), m_Desc, STEP_LIMIT));
			return GoalStatus::Failed;
		}

		switch (m_Phase)
		{
		case Phase::Navigating:
		{
			if (auto s = HandleNavigating(ctx); s.has_value())
			{
				return s.value();
			}
			break;
		}

		case Phase::Acting:
		{
			// Stop path: let the Navigator walk the cursor to the "Stop" item and Select it.
			if (auto nav_cmd = ctx.navigator.OnPageUpdate(ctx.page, ctx.highlighted_line); nav_cmd.has_value())
			{
				ctx.Emit(nav_cmd.value());
			}
			if (ctx.navigator.IsComplete())
			{
				return ctx.navigator.IsSuccess() ? GoalStatus::Done : GoalStatus::Failed;
			}
			break;
		}

		case Phase::Settle:
		{
			// Start path: the Select has been queued; the action is one-shot, so we are done.
			return GoalStatus::Done;
		}
		}

		return GoalStatus::Running;
	}

	SpaSwitchGoal::SpaSwitchGoal(uint8_t switch_number, uint8_t button_number, std::string function) :
		m_SwitchNumber(switch_number),
		m_ButtonNumber(button_number),
		m_Function(std::move(function)),
		m_RowTag(std::format("{}:{}", switch_number, button_number)),
		m_Desc(std::format("spa-switch {}:{} -> '{}'", switch_number, button_number, m_Function))
	{
	}

	std::optional<GoalStatus> SpaSwitchGoal::HandleToSystemSetup(KeypadContext& ctx)
	{
		// Reuse the proven navigator to reach System Setup, then hand off to the screen-driven
		// walk (the Spa Switch sub-pages -- especially the number-of-switches page -- need bare
		// Selects without cursor moves, which the navigator's edge model does not express).
		if (!m_Started)
		{
			LogInfo(Channel::Devices, std::format("OneTouch ({}): Navigating to System Setup for {}", ctx.DeviceId(), m_Desc));
			ctx.navigator.NavigateTo(Navigation::PageId::SystemSetup);
			m_Started = true;
			m_StepCount = 0;
		}

		if (auto nav_cmd = ctx.navigator.OnPageUpdate(ctx.page, ctx.highlighted_line); nav_cmd.has_value())
		{
			ctx.Emit(nav_cmd.value());
		}

		if (ctx.navigator.IsComplete())
		{
			if (ctx.navigator.IsSuccess())
			{
				ctx.navigator.Reset();   // navigation done; the rest is screen-driven
				m_CursorStuck = 0;
				m_Phase = Phase::SelectSpaSwitch;
			}
			else
			{
				return GoalStatus::Failed;
			}
		}
		return std::nullopt;
	}

	std::optional<GoalStatus> SpaSwitchGoal::HandleSelectSpaSwitch(KeypadContext& ctx)
	{
		// On the System Setup menu: find the "Spa Switch" item (scrolling if below the fold),
		// move the cursor onto it, then Select to open the Spa Switch number page.
		if (auto line = FindLineStartingWith(ctx.page, "Spa Switch"); line.has_value())
		{
			m_CursorStuck = 0;
			if (ctx.MoveCursorToward(line.value()))
			{
				ctx.Emit(Navigation::NavKeyCommand::Select);
				m_Phase = Phase::PassNumberPage;
			}
		}
		else
		{
			ctx.Emit(Navigation::NavKeyCommand::LineDown);   // scroll the list to reveal it
			if (++m_CursorStuck > MAX_SCROLL)
			{
				LogWarning(Channel::Devices, std::format("OneTouch ({}): 'Spa Switch' menu item not found", ctx.DeviceId()));
				return GoalStatus::Failed;
			}
		}
		return std::nullopt;
	}

	std::optional<GoalStatus> SpaSwitchGoal::HandlePassNumberPage(KeypadContext& ctx)
	{
		// The "Spa Switch / Setup" number-of-switches page (line 1 == "Setup"). Press a BARE
		// Select to advance to the Button Setup list WITHOUT moving the cursor -- moving it
		// would change the configured switch count.
		if (LineText(ctx.page, 1) == "Setup")
		{
			ctx.Emit(Navigation::NavKeyCommand::Select);
			m_Phase = Phase::ToRow;
			m_CursorStuck = 0;
		}
		return std::nullopt;   // else: still transitioning -- wait for the page
	}

	std::optional<GoalStatus> SpaSwitchGoal::HandleToRow(KeypadContext& ctx)
	{
		// The "Button Setup" list (line 1 contains "Button Setup"). Find the "S:B" row, move
		// the cursor onto it, Select to open that button's function picker.
		if (LineText(ctx.page, 1).contains("Button Setup"))
		{
			if (auto line = FindLineStartingWith(ctx.page, m_RowTag); line.has_value())
			{
				m_CursorStuck = 0;
				if (ctx.MoveCursorToward(line.value()))
				{
					ctx.Emit(Navigation::NavKeyCommand::Select);
					m_FunctionAtLastKey.reset();
					m_Phase = Phase::CyclePicker;
				}
			}
			else
			{
				ctx.Emit(Navigation::NavKeyCommand::LineDown);   // scroll to reveal the row
				if (++m_CursorStuck > MAX_SCROLL)
				{
					LogWarning(Channel::Devices, std::format("OneTouch ({}): button row '{}' not found", ctx.DeviceId(), m_RowTag));
					return GoalStatus::Failed;
				}
			}
		}
		return std::nullopt;   // else: still transitioning -- wait
	}

	bool SpaSwitchGoal::OnPicker(const KeypadContext& ctx) const
	{
		return LineText(ctx.page, 1).contains("Button") && LineText(ctx.page, 1).contains(m_RowTag);
	}

	std::optional<GoalStatus> SpaSwitchGoal::HandleCyclePicker(KeypadContext& ctx)
	{
		// The per-button picker (line 1 == "Button <S:B>"). Cycle (LineUp) until the selected
		// function (line 3) matches the target, then commit. A name that comes back is not the end of
		// the list, because auxiliaries can have equal names. So only the number of keys ends the search.
		if (OnPicker(ctx))
		{
			auto current = DisplayedFunctionOnRow(ctx.page, PICKER_FUNCTION_LINE);
			if (!current.has_value())
			{
				return std::nullopt;   // not rendered yet -- wait
			}

			if (EqualsCaseInsensitive(current.value(), m_Function))
			{
				m_Phase = Phase::Commit;
				return std::nullopt;
			}

			// The panel did not show the effect of the last key yet, or the next function has the same name.
			if ((m_FunctionAtLastKey == current) && (++m_WaitCount < REPEAT_KEY_AFTER))
			{
				return std::nullopt;
			}

			if (++m_PickerKeys > PICKER_KEY_LIMIT)
			{
				LogWarning(Channel::Devices, std::format("OneTouch ({}): function '{}' not offered by the picker for {}", ctx.DeviceId(), m_Function, m_RowTag));
				ctx.Emit(Navigation::NavKeyCommand::Back);   // leave without a change
				return GoalStatus::Failed;
			}

			ctx.Emit(Navigation::NavKeyCommand::LineUp);   // cycle to the next function
			m_FunctionAtLastKey = current;
			m_WaitCount = 0;
		}
		return std::nullopt;   // else: not on the picker yet -- wait
	}

	std::optional<GoalStatus> SpaSwitchGoal::HandleVerify(const KeypadContext& ctx)
	{
		std::string shown;
		if (LineText(ctx.page, 1).contains("Button Setup"))
		{
			if (const auto line = FindLineStartingWith(ctx.page, m_RowTag); line.has_value())
			{
				if (const auto row = Utility::ParseSpaSwitchAssignmentLine(LineText(ctx.page, line.value())); row.has_value())
				{
					shown = row->function;
				}
			}
		}

		if (EqualsCaseInsensitive(shown, m_Function))
		{
			return GoalStatus::Done;
		}

		if (++m_WaitCount > VERIFY_LIMIT)
		{
			LogWarning(Channel::Devices, std::format("OneTouch ({}): {} not confirmed, the panel shows '{}'", ctx.DeviceId(), m_Desc, shown));
			return GoalStatus::Failed;
		}
		return std::nullopt;
	}

	GoalStatus SpaSwitchGoal::Step(KeypadContext& ctx)
	{
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("SpaSwitchGoal::Step", std::source_location::current());

		if (m_Started)
		{
			++m_StepCount;
		}

		if (m_Started && (m_StepCount > STEP_LIMIT))
		{
			LogWarning(Channel::Devices, std::format("OneTouch ({}): {} exceeded {} steps - abandoning", ctx.DeviceId(), m_Desc, STEP_LIMIT));
			return GoalStatus::Failed;
		}

		using enum Phase;
		switch (m_Phase)
		{
		case ToSystemSetup:
			if (auto s = HandleToSystemSetup(ctx); s.has_value()) { return s.value(); }
			break;

		case SelectSpaSwitch:
			if (auto s = HandleSelectSpaSwitch(ctx); s.has_value()) { return s.value(); }
			break;

		case PassNumberPage:
			if (auto s = HandlePassNumberPage(ctx); s.has_value()) { return s.value(); }
			break;

		case ToRow:
			if (auto s = HandleToRow(ctx); s.has_value()) { return s.value(); }
			break;

		case CyclePicker:
			if (auto s = HandleCyclePicker(ctx); s.has_value()) { return s.value(); }
			break;

		case Commit:
		{
			// Save only the function that the picker shows now. It can have changed since the last
			// poll, and so can the page.
			if (!OnPicker(ctx)) { break; }
			if (const auto current = DisplayedFunctionOnRow(ctx.page, PICKER_FUNCTION_LINE); !current.has_value() || !EqualsCaseInsensitive(current.value(), m_Function))
			{
				m_Phase = CyclePicker;
				break;
			}

			// Select writes the chosen function and leaves the picker (back to the Button Setup
			// list, which then shows "S:B  <function>").
			ctx.Emit(Navigation::NavKeyCommand::Select);
			m_WaitCount = 0;
			m_Phase = Verify;
			break;
		}

		case Verify:
			if (auto s = HandleVerify(ctx); s.has_value()) { return s.value(); }
			break;
		}

		return GoalStatus::Running;
	}

	//=========================================================================
	// Controller-schedule WRITE. RE'd from captures/onetouch_program.cap; see
	// docs/onetouch_schedule_protocol.md (write path).
	//=========================================================================

	ScheduleWriteGoal::ScheduleWriteGoal(ScheduleWriteOp op, Scheduling::ControllerSchedule existing, Scheduling::ControllerSchedule program, std::string desc) :
		m_Op(op),
		m_Existing(std::move(existing)),
		m_Program(std::move(program)),
		m_Desc(std::move(desc))
	{
	}

	bool ScheduleWriteGoal::OnDetailPage(const KeypadContext& ctx) const
	{
		// The LIST's line 0 is the "Program" title; the detail page's line 0 is the equipment name
		// and it carries either "Pgm N of M" (line 2), a "No Programs" row, or a Change row.
		if (LineText(ctx.page, 0).contains("Program")) { return false; }
		return LineText(ctx.page, 2).contains("Pgm ")
			|| IsNoProgramsPage(ctx.page)
			|| LineText(ctx.page, CHANGE_ROW).contains("Change");
	}

	bool ScheduleWriteGoal::OnEditorPage(const KeypadContext& ctx) const
	{
		const std::string title = LineText(ctx.page, TITLE_LINE);
		return title.contains("New Program") || title.contains("Change Program");
	}

	std::optional<std::pair<int, int>> ScheduleWriteGoal::DisplayedTime(const KeypadContext& ctx, uint8_t line) const
	{
		if (line >= ctx.page.Size())
		{
			return std::nullopt;
		}

		// Reuse the read-path parser: hand the line to ParseProgramDetailLines shaped as a minimal
		// detail page and read back the field we asked for (ONE 12h->24h decode, no duplicate here).
		std::vector lines(6, std::string{});
		lines[0] = "X";              // non-empty target so the parse is not rejected
		lines[3] = "ON  1:00 AM";    // placeholder for the row we are NOT reading
		lines[4] = "OFF 1:00 AM";
		lines[5] = "All Days";
		const uint8_t slot = (line == OFF_LINE) ? 4 : 3;
		lines[slot] = ctx.page[line].Text;

		const auto parsed = ParseProgramDetailLines(lines);
		if (!parsed.has_value())
		{
			return std::nullopt;
		}
		return (slot == 4)
			? std::pair<int, int>{ parsed->off_hour, parsed->off_minute }
			: std::pair<int, int>{ parsed->on_hour, parsed->on_minute };
	}

	std::optional<uint8_t> ScheduleWriteGoal::DisplayedDays(const KeypadContext& ctx, uint8_t line) const
	{
		if (line >= ctx.page.Size())
		{
			return std::nullopt;
		}
		return ParseDaysRow(ctx.page[line].Text);
	}

	std::optional<GoalStatus> ScheduleWriteGoal::StepHour(KeypadContext& ctx, uint8_t line, int target_hour, Phase next)
	{
		using enum Navigation::NavKeyCommand;

		// Step a 12h+meridiem hour wheel (24 positions) toward target_hour closed-loop: read the
		// echoed value, emit ONE key the shorter way round, Select once matched. Advances to next.
		if (!OnEditorPage(ctx)) { return std::nullopt; }   // page mid-transition; wait
		auto cur = DisplayedTime(ctx, line);
		if (!cur.has_value()) { return std::nullopt; }     // value blanked mid-render; wait
		if (cur->first == target_hour)
		{
			ctx.Emit(Select);   // commit the hour, advance to the minute
			m_Phase = next;
			m_FieldStep = 0;
			return std::nullopt;
		}
		if (++m_FieldStep > MAX_STEP) { return GoalStatus::Failed; }
		const int forward = ((target_hour - cur->first) + 24) % 24;   // steps if we go LineUp (+1/step)
		ctx.Emit((forward <= 12) ? LineUp : LineDown);
		return std::nullopt;
	}

	std::optional<GoalStatus> ScheduleWriteGoal::StepMinute(KeypadContext& ctx, uint8_t line, int target_minute, Phase next)
	{
		using enum Navigation::NavKeyCommand;

		// Step a 0-59 minute wheel toward target_minute closed-loop, then Select to advance.
		if (!OnEditorPage(ctx)) { return std::nullopt; }
		auto cur = DisplayedTime(ctx, line);
		if (!cur.has_value()) { return std::nullopt; }
		if (cur->second == target_minute)
		{
			ctx.Emit(Select);
			m_Phase = next;
			m_FieldStep = 0;
			return std::nullopt;
		}
		if (++m_FieldStep > MAX_STEP) { return GoalStatus::Failed; }
		const int forward = ((target_minute - cur->second) + 60) % 60;
		ctx.Emit((forward <= 30) ? LineUp : LineDown);
		return std::nullopt;
	}

	std::optional<GoalStatus> ScheduleWriteGoal::HandleToProgramMenu(KeypadContext& ctx)
	{
		// Reuse the proven navigator to reach the Program equipment-list page, then hand off to
		// the screen-driven walk (the list scroll + detail + editor need bare content-driven
		// cursoring the navigator's edge model does not express).
		if (!m_Started)
		{
			LogInfo(Channel::Devices, std::format("OneTouch ({}): Navigating to Program menu for {}", ctx.DeviceId(), m_Desc));
			ctx.navigator.NavigateTo(Navigation::PageId::Program);
			m_Started = true;
			m_StepCount = 0;
		}

		if (auto nav_cmd = ctx.navigator.OnPageUpdate(ctx.page, ctx.highlighted_line); nav_cmd.has_value())
		{
			ctx.Emit(nav_cmd.value());
		}

		if (ctx.navigator.IsComplete())
		{
			if (ctx.navigator.IsSuccess())
			{
				ctx.navigator.Reset();   // navigation done; the rest is screen-driven
				m_FieldStep = 0;
				m_Phase = Phase::SelectEquipment;
			}
			else
			{
				return GoalStatus::Failed;
			}
		}
		return std::nullopt;
	}

	std::optional<GoalStatus> ScheduleWriteGoal::HandleSelectEquipment(KeypadContext& ctx)
	{
		// On the Program equipment LIST: find the target equipment row (scrolling if below the
		// fold), move the cursor onto it, Select -> its detail page. Guard against acting once
		// the detail page has already rendered (a fast transition).
		if (OnDetailPage(ctx))
		{
			m_FieldStep = 0;
			m_Phase = Phase::ChooseAction;
			return GoalStatus::Running;
		}

		// Match the whole name: "Spa" is also how "Spa Heat" and "Spa Jets" start.
		std::vector<uint8_t> rows;
		for (uint8_t row = PROGRAM_LIST_FIRST_ROW; row <= PROGRAM_LIST_LAST_ROW; ++row)
		{
			if (EqualsCaseInsensitive(LineText(ctx.page, row), m_Program.target)) { rows.push_back(row); }
		}

		if (rows.size() > 1)
		{
			LogWarning(Channel::Devices, std::format("OneTouch ({}): {} refused -- the panel lists more than one '{}'", ctx.DeviceId(), m_Desc, m_Program.target));
			return GoalStatus::Failed;
		}
		if (!rows.empty())
		{
			m_FieldStep = 0;
			if (ctx.MoveCursorToward(rows.front()))
			{
				ctx.Emit(Navigation::NavKeyCommand::Select);
				m_Phase = Phase::ChooseAction;
			}
		}
		else
		{
			ctx.Emit(Navigation::NavKeyCommand::LineDown);   // scroll the list to reveal the equipment
			if (++m_FieldStep > MAX_STEP)
			{
				LogWarning(Channel::Devices, std::format("OneTouch ({}): equipment '{}' not found in the Program list", ctx.DeviceId(), m_Program.target));
				return GoalStatus::Failed;
			}
		}
		return std::nullopt;
	}

	std::optional<GoalStatus> ScheduleWriteGoal::HandleChooseAction(KeypadContext& ctx)
	{
		// On the per-equipment detail page. Delete: cursor to the Delete row and Select ->
		// immediate removal (NO confirm). Create: cursor to Add; Edit: cursor to Change -> editor.
		if (!OnDetailPage(ctx)) { return std::nullopt; }   // still transitioning -- wait

		// Change and Delete act on whichever program is on screen, and Delete has no confirmation.
		// So press nothing until the screen shows the right equipment and, for Edit/Delete, the
		// program the caller named. An equipment can hold several programs; paging to another one
		// is not decoded, so a request for a program that is not on screen is refused.
		const bool right_equipment = EqualsCaseInsensitive(LineText(ctx.page, 0), m_Program.target);
		if (right_equipment && (m_Op == ScheduleWriteOp::Delete) && IsNoProgramsPage(ctx.page))
		{
			return GoalStatus::Done;   // nothing to delete -- treat as done
		}
		if (!right_equipment || ((m_Op != ScheduleWriteOp::Create) && !ShowsExistingProgram(ctx)))
		{
			if (++m_MismatchFrames <= MISMATCH_LIMIT) { return std::nullopt; }   // may still be rendering
			LogWarning(Channel::Devices, std::format("OneTouch ({}): {} refused -- the panel shows '{}' ({}), not the requested program",
				ctx.DeviceId(), m_Desc, LineText(ctx.page, 0), LineText(ctx.page, 2)));
			return GoalStatus::Failed;
		}
		m_MismatchFrames = 0;

		if (m_Op == ScheduleWriteOp::Delete)
		{
			if (ctx.MoveCursorToward(DELETE_ROW))
			{
				int index = 0;
				ParseProgramDetailPage(ctx.page, &index, &m_ProgramCount);
				ctx.Emit(Navigation::NavKeyCommand::Select);   // immediate delete, no confirm
				m_Phase = Phase::VerifyGone;
			}
			return std::nullopt;
		}

		if (const uint8_t action_row = (m_Op == ScheduleWriteOp::Edit) ? CHANGE_ROW : ADD_ROW; ctx.MoveCursorToward(action_row))
		{
			ctx.Emit(Navigation::NavKeyCommand::Select);   // -> the editor
			m_FieldStep = 0;
			m_Phase = Phase::EnterEditor;
		}
		return std::nullopt;
	}

	bool ScheduleWriteGoal::ShowsExistingProgram(const KeypadContext& ctx) const
	{
		const auto parsed = ParseProgramDetailPage(ctx.page);
		return parsed.has_value() && Scheduling::IsSameProgram(parsed.value(), m_Existing);
	}

	std::optional<GoalStatus> ScheduleWriteGoal::HandleSetDays(KeypadContext& ctx)
	{
		// Step the days wheel to the target selection, then Select -> the program SAVES and the
		// panel returns to the detail page. Closed-loop on the echoed days row; a validated
		// candidate (CheckControllerCandidate) is always reachable.
		if (!OnEditorPage(ctx)) { return std::nullopt; }
		auto cur = DisplayedDays(ctx, DAYS_LINE);
		if (!cur.has_value()) { return std::nullopt; }   // days row blanked mid-render; wait
		if (cur.value() == (m_Program.days_of_week & DayMask::AllDays))
		{
			ctx.Emit(Navigation::NavKeyCommand::Select);   // commit days -> SAVE -> detail page
			m_Phase = Phase::Verify;
			m_FieldStep = 0;
			return std::nullopt;
		}
		if (++m_FieldStep > MAX_STEP) { return GoalStatus::Failed; }
		ctx.Emit(Navigation::NavKeyCommand::LineUp);   // cycle the days wheel (bounded)
		return std::nullopt;
	}

	std::optional<GoalStatus> ScheduleWriteGoal::HandleVerify(KeypadContext& ctx)
	{
		// The program saved and the panel returned to the detail page. Re-parse it and confirm it
		// now carries the target program (target + on/off + days). Dwell until it renders.
		if (!OnDetailPage(ctx)) { return std::nullopt; }
		if (const auto parsed = ParseProgramDetailPage(ctx.page); parsed.has_value() && Scheduling::IsSameProgram(parsed.value(), m_Program))
		{
			return GoalStatus::Done;
		}
		return std::nullopt;
	}

	std::optional<GoalStatus> ScheduleWriteGoal::HandleVerifyGone(KeypadContext& ctx)
	{
		// Delete complete once the detail page shows "No Programs" (or no longer parses as a
		// program-detail), or -- when the equipment had several -- shows a different program or a
		// lower "of M" count. Dwell until the panel re-renders.
		if (!OnDetailPage(ctx)) { return std::nullopt; }
		if (IsNoProgramsPage(ctx.page))
		{
			return GoalStatus::Done;
		}
		int index = 0;
		int count = 0;
		if (const auto parsed = ParseProgramDetailPage(ctx.page, &index, &count);
			!parsed.has_value() || !Scheduling::IsSameProgram(parsed.value(), m_Existing) || (count < m_ProgramCount))
		{
			return GoalStatus::Done;
		}
		return std::nullopt;
	}

	GoalStatus ScheduleWriteGoal::Step(KeypadContext& ctx)
	{
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("ScheduleWriteGoal::Step", std::source_location::current());

		// Frame backstop so a mis-detected page can never wedge NormalOperation.
		if (m_Started)
		{
			++m_StepCount;
		}

		if (m_Started && (m_StepCount > STEP_LIMIT))
		{
			LogWarning(Channel::Devices, std::format("OneTouch ({}): {} exceeded {} steps - abandoning", ctx.DeviceId(), m_Desc, STEP_LIMIT));
			return GoalStatus::Failed;
		}

		using enum Phase;
		switch (m_Phase)
		{
		case ToProgramMenu:
			if (auto s = HandleToProgramMenu(ctx); s.has_value()) { return s.value(); }
			break;

		case SelectEquipment:
			if (auto s = HandleSelectEquipment(ctx); s.has_value()) { return s.value(); }
			break;

		case ChooseAction:
			if (auto s = HandleChooseAction(ctx); s.has_value()) { return s.value(); }
			break;

		case EnterEditor:
		{
			// Wait for the Add/Change editor to render, then begin field entry at ON-hour. The panel
			// reports NO field highlight, so the active field is tracked purely by phase progression.
			if (OnEditorPage(ctx))
			{
				m_FieldStep = 0;
				m_Phase = Phase::SetOnHour;
			}
			break;
		}

		case Phase::SetOnHour:
			if (auto s = StepHour(ctx, ON_LINE, m_Program.on_hour, Phase::SetOnMinute); s.has_value()) { return s.value(); }
			break;

		case Phase::SetOnMinute:
			if (auto s = StepMinute(ctx, ON_LINE, m_Program.on_minute, Phase::SetOffHour); s.has_value()) { return s.value(); }
			break;

		case Phase::SetOffHour:
			if (auto s = StepHour(ctx, OFF_LINE, m_Program.off_hour, Phase::SetOffMinute); s.has_value()) { return s.value(); }
			break;

		case Phase::SetOffMinute:
			if (auto s = StepMinute(ctx, OFF_LINE, m_Program.off_minute, Phase::SetDays); s.has_value()) { return s.value(); }
			break;

		case Phase::SetDays:
			if (auto s = HandleSetDays(ctx); s.has_value()) { return s.value(); }
			break;

		case Phase::Verify:
			if (auto s = HandleVerify(ctx); s.has_value()) { return s.value(); }
			break;

		case Phase::VerifyGone:
			if (auto s = HandleVerifyGone(ctx); s.has_value()) { return s.value(); }
			break;
		}

		return GoalStatus::Running;
	}

}
// namespace AqualinkAutomate::Devices::OneTouch
