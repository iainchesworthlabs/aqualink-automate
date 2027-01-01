#include <algorithm>
#include <array>
#include <charconv>
#include <format>
#include <iterator>
#include <source_location>
#include <utility>

#include "devices/onetouch/onetouch_chemlink_goal.h"
#include "devices/onetouch/onetouch_screen_reader.h"
#include "formatters/jandy_device_formatters.h"
#include "logging/logging.h"
#include "navigation/menu_model.h"
#include "profiling/factories/profiling_unit_factory.h"

using namespace AqualinkAutomate::Logging;

namespace AqualinkAutomate::Devices::OneTouch
{

	namespace
	{
		using Kernel::ChemistrySettingIds;
		using enum Kernel::ChemistrySettingIds;

		constexpr std::string_view SYSTEM_SETUP_TITLE{ "System Setup" };
		constexpr std::string_view CHEMLINK_NAME{ "ChemLink" };

		struct SetupPage
		{
			std::string_view menu_row;   // on the ChemLink page
			std::string_view title;
		};
		constexpr SetupPage ORP_PAGE{ "ORP Setup", "ORP Setup:" };
		constexpr SetupPage PH_PAGE{ "PH  Setup", "PH Setup:" };

		struct SettingRow
		{
			ChemistrySettingIds id;
			const SetupPage* page;
			std::string_view label;
			int (*to_value)(int number, std::string_view unit);   // negative if the unit is wrong
		};

		int Plain(int number, std::string_view unit)
		{
			return unit.empty() ? number : -1;
		}

		int Minutes(int number, std::string_view unit)
		{
			return EqualsCaseInsensitive(unit, "Min") ? number : -1;
		}

		int Milliseconds(int number, std::string_view unit)
		{
			constexpr int PER_SECOND{ 1'000 };
			constexpr int PER_MINUTE{ 60'000 };

			if (EqualsCaseInsensitive(unit, "mS"))  { return number; }
			if (EqualsCaseInsensitive(unit, "Sec")) { return number * PER_SECOND; }
			if (EqualsCaseInsensitive(unit, "Min")) { return number * PER_MINUTE; }
			return -1;
		}

		constexpr std::array SETTING_ROWS
		{
			SettingRow{ OrpSetpoint,  &ORP_PAGE, "Set Point", Plain },
			SettingRow{ OrpHighAlert, &ORP_PAGE, "HI Alert",  Plain },
			SettingRow{ OrpLowAlert,  &ORP_PAGE, "LOW Alert", Plain },
			SettingRow{ OrpFeedTime,  &ORP_PAGE, "Feed Tm",   Milliseconds },
			SettingRow{ OrpDelay,     &ORP_PAGE, "Delay OT",  Minutes },
			SettingRow{ OrpWaitForPh, &ORP_PAGE, "Wait PH",   nullptr },
			SettingRow{ OrpStopPh,    &ORP_PAGE, "Stop PH",   nullptr },
			SettingRow{ PhSetpoint,   &PH_PAGE,  "Set Point", Plain },
			SettingRow{ PhHighAlert,  &PH_PAGE,  "HI Alert",  Plain },
			SettingRow{ PhLowAlert,   &PH_PAGE,  "LOW Alert", Plain },
			SettingRow{ PhFeedTime,   &PH_PAGE,  "Feed Tm",   Milliseconds },
			SettingRow{ PhDelay,      &PH_PAGE,  "Delay OT",  Minutes }
		};

		const SettingRow& RowOf(ChemistrySettingIds id)
		{
			return *std::ranges::find(SETTING_ROWS, id, &SettingRow::id);
		}

		std::string Trimmed(std::string_view text)
		{
			return SanitiseFunctionText(text);
		}

		// The value of a row in the unit of ChemistryControllerChange, or empty if the text is not complete.
		std::optional<int> ShownValue(const Utility::ScreenDataPage& page, ChemistrySettingIds id)
		{
			const auto& row = RowOf(id);
			const auto line = FindLineStartingWith(page, row.label);
			if (!line.has_value())
			{
				return std::nullopt;
			}

			const auto text = Trimmed(LineText(page, line.value()).substr(row.label.size()));
			if (nullptr == row.to_value)
			{
				if (EqualsCaseInsensitive(text, "Yes")) { return 1; }
				if (EqualsCaseInsensitive(text, "No"))  { return 0; }
				return std::nullopt;
			}
			if ((Milliseconds == row.to_value) && text.starts_with("Cont"))
			{
				return Kernel::CONTINUOUS_FEED;
			}

			int number{ 0 };
			const auto* const end = text.data() + text.size();
			auto [next, error] = std::from_chars(text.data(), end, number);
			if (std::errc{} != error)
			{
				return std::nullopt;
			}

			// Only the pH values have a decimal: "7.4" is 74 tenths.
			const bool is_ph = (PhSetpoint == id) || (PhHighAlert == id) || (PhLowAlert == id);
			if (is_ph)
			{
				constexpr int TENTHS_PER_UNIT{ 10 };
				int tenths{ 0 };
				if ((end == next) || ('.' != *next))
				{
					return std::nullopt;
				}
				const auto decimal = std::from_chars(next + 1, end, tenths);
				if ((std::errc{} != decimal.ec) || (next + 2 != decimal.ptr))
				{
					return std::nullopt;
				}
				number = (number * TENTHS_PER_UNIT) + tenths;
				next = decimal.ptr;
			}

			const int value = row.to_value(number, Trimmed({ next, end }));
			return (value < 0) ? std::nullopt : std::optional{ value };
		}

		// Is the change of a row in progress? The panel then removes the cursor and highlights the value.
		bool IsEditing(const KeypadContext& ctx, std::size_t line)
		{
			return (Navigation::Navigator::CURSOR_LINE_NONE == ctx.highlighted_line) && ctx.page[line].HighlightRange.has_value();
		}

		bool IsOnChemlinkPage(const KeypadContext& ctx)
		{
			return LineText(ctx.page, 0).starts_with(CHEMLINK_NAME);
		}

		std::string DescribeScreen(const KeypadContext& ctx)
		{
			// The panel sends the two readings of the ChemLink page again and again.
			constexpr std::size_t FIRST_READING{ 2 };
			constexpr std::size_t LAST_READING{ 3 };

			std::string text = std::format("cursor {}", ctx.highlighted_line);
			for (std::size_t line = 0; line < ctx.page.Size(); ++line)
			{
				const bool is_reading = IsOnChemlinkPage(ctx) && (line >= FIRST_READING) && (line <= LAST_READING);
				text += std::format(" | {}{}", is_reading ? "" : LineText(ctx.page, line), IsEditing(ctx, line) ? " <editor>" : "");
			}
			return text;
		}

		// The shorter way in the list of values, which is a circle.
		Navigation::NavKeyCommand KeyToward(ChemistrySettingIds id, int now, int target)
		{
			const auto values = Kernel::PossibleValues(id);
			const auto from = std::ranges::find(values, now);
			if (values.end() == from)
			{
				return Navigation::NavKeyCommand::LineUp;   // for example 6.0, which the list of the panel does not have
			}

			const auto size = std::ssize(values);
			const auto steps_up = (std::distance(from, std::ranges::find(values, target)) + size) % size;
			return (steps_up * 2 <= size) ? Navigation::NavKeyCommand::LineUp : Navigation::NavKeyCommand::LineDown;
		}
	}
	// unnamed namespace

	ChemlinkGoal::ChemlinkGoal(Kernel::ChemistryControllerChange change) :
		m_Remaining(std::move(change)),
		m_Desc(std::format("change the ChemLink: {}", Kernel::Describe(m_Remaining)))
	{
	}

	GoalStatus ChemlinkGoal::Step(KeypadContext& ctx)
	{
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("ChemlinkGoal::Step", std::source_location::current());

		if (m_Remaining.empty() && !m_Started)
		{
			return GoalStatus::Done;
		}
		if (++m_StepCount > STEP_LIMIT)
		{
			Fail(ctx, "it took too long");
			return GoalStatus::Failed;
		}

		StepPhase(ctx);
		if (GoalStatus::Done == m_Result)
		{
			// If the goal saved a value, only the message to the ChemLink proves the change.
			ctx.result_shown = !m_Saved;
		}
		return m_Result.value_or(GoalStatus::Running);
	}

	void ChemlinkGoal::StepPhase(KeypadContext& ctx)
	{
		if (Phase::ToSystemSetup == m_Phase)
		{
			GoToSystemSetup(ctx);
			return;
		}
		if (!IsSettled(ctx))
		{
			return;
		}

		switch (m_Phase)
		{
		case Phase::OpenChemlink: SelectMenuRow(ctx, SYSTEM_SETUP_TITLE, CHEMLINK_NAME, Phase::OpenPart); break;
		case Phase::OpenPart:     SelectMenuRow(ctx, CHEMLINK_NAME, RowOf(Id()).page->menu_row, Phase::SelectRow); break;
		case Phase::SelectRow:    SelectRow(ctx); break;
		case Phase::ChangeValue:  ChangeValue(ctx); break;
		case Phase::CheckSaved:   CheckSaved(ctx); break;
		default:                  Leave(ctx); break;
		}
	}

	bool ChemlinkGoal::IsSettled(const KeypadContext& ctx)
	{
		auto screen = DescribeScreen(ctx);
		if (screen != m_LastScreen)
		{
			m_LastScreen = std::move(screen);
			m_QuietPolls = 0;
			m_ChangedSinceKey = true;
			return false;
		}
		return ++m_QuietPolls >= (m_ChangedSinceKey ? SETTLED_AFTER_CHANGE : SETTLED_NO_CHANGE);
	}

	void ChemlinkGoal::Press(KeypadContext& ctx, Navigation::NavKeyCommand key)
	{
		ctx.Emit(key);
		m_QuietPolls = 0;
		m_ChangedSinceKey = false;
	}

	void ChemlinkGoal::Enter(Phase phase)
	{
		m_Phase = phase;
		m_WaitCount = 0;
		m_KeyCount = 0;
	}

	void ChemlinkGoal::Wait(const KeypadContext& ctx, std::string_view what)
	{
		if (++m_WaitCount > WAIT_LIMIT)
		{
			Fail(ctx, std::format("the panel did not show {}", what));
		}
	}

	void ChemlinkGoal::Fail(const KeypadContext& ctx, std::string_view reason)
	{
		LogWarning(Channel::Devices, std::format("OneTouch ({}): Cannot {}: {}. Screen: {}", ctx.DeviceId(), m_Desc, reason, DescribeScreen(ctx)));
		m_Failed = true;
		Enter(Phase::Leave);
	}

	void ChemlinkGoal::GoToSystemSetup(KeypadContext& ctx)
	{
		if (!std::exchange(m_Started, true))
		{
			ctx.navigator.NavigateTo(Navigation::PageId::SystemSetup);
		}

		if (const auto key = ctx.navigator.OnPageUpdate(ctx.page, ctx.highlighted_line); key.has_value())
		{
			ctx.Emit(key.value());
		}
		if (!ctx.navigator.IsComplete())
		{
			return;
		}
		if (!ctx.navigator.IsSuccess())
		{
			Fail(ctx, "the System Setup menu did not open");
			m_Result = GoalStatus::Failed;
			return;
		}

		ctx.navigator.Reset();
		Enter(Phase::OpenChemlink);
	}

	bool ChemlinkGoal::IsCursorOn(KeypadContext& ctx, std::optional<std::uint8_t> line, std::string_view name)
	{
		if (line.has_value() && (line.value() == ctx.highlighted_line))
		{
			return true;
		}

		if (++m_KeyCount > ROW_KEY_LIMIT)
		{
			Fail(ctx, std::format("the cursor did not go to '{}'", name));
			return false;
		}
		const bool is_above = line.has_value() && (Navigation::Navigator::CURSOR_LINE_NONE != ctx.highlighted_line) && (line.value() < ctx.highlighted_line);
		Press(ctx, is_above ? Navigation::NavKeyCommand::LineUp : Navigation::NavKeyCommand::LineDown);
		return false;
	}

	void ChemlinkGoal::SelectMenuRow(KeypadContext& ctx, std::string_view title, std::string_view row, Phase next)
	{
		if (!LineText(ctx.page, 0).starts_with(title))
		{
			Wait(ctx, std::format("the page '{}'", title));
			return;
		}

		// The title of the ChemLink page has the same name as its row in the menu.
		auto line = FindLineStartingWith(ctx.page, row);
		if (0 == line)
		{
			line = std::nullopt;
		}
		if (IsCursorOn(ctx, line, row))
		{
			Press(ctx, Navigation::NavKeyCommand::Select);
			Enter(next);
		}
	}

	void ChemlinkGoal::SelectRow(KeypadContext& ctx)
	{
		const auto& row = RowOf(Id());
		if (!LineText(ctx.page, 0).starts_with(row.page->title))
		{
			Wait(ctx, std::format("the page '{}'", row.page->title));
			return;
		}

		// A new page shows some rows without a value first.
		Kernel::ChemistryControllerChange present;
		for (const auto& entry : SETTING_ROWS)
		{
			if (entry.page != row.page)
			{
				continue;
			}
			const auto value = ShownValue(ctx.page, entry.id);
			const bool is_necessary = (entry.id == row.id) || (Plain == entry.to_value);   // the row, the targets and their limits
			if (value.has_value())
			{
				present.emplace(entry.id, value.value());
			}
			else if (is_necessary)
			{
				Wait(ctx, std::format("the value of '{}'", entry.label));
				return;
			}
		}
		if (!Kernel::KeepsTargetBetweenAlerts(present, m_Remaining))
		{
			Fail(ctx, "a target is not between its alert limits");
			return;
		}

		if (Target() == present.at(Id()))
		{
			CheckSaved(ctx);
			return;
		}
		if (IsCursorOn(ctx, FindLineStartingWith(ctx.page, row.label), row.label))
		{
			Press(ctx, Navigation::NavKeyCommand::Select);
			Enter(Phase::ChangeValue);
		}
	}

	void ChemlinkGoal::ChangeValue(KeypadContext& ctx)
	{
		const auto& row = RowOf(Id());
		const auto line = FindLineStartingWith(ctx.page, row.label);
		const auto value = ShownValue(ctx.page, Id());

		// The keys do something different outside of the editor.
		if (!LineText(ctx.page, 0).starts_with(row.page->title) || !line.has_value() || !IsEditing(ctx, line.value()) || !value.has_value())
		{
			Wait(ctx, std::format("the editor for '{}'", row.label));
			return;
		}

		if (Target() == value)
		{
			Press(ctx, Navigation::NavKeyCommand::Select);
			ctx.command_sent = (1 == m_Remaining.size());
			m_Saved = true;
			Enter(Phase::CheckSaved);
			return;
		}
		if (++m_KeyCount > VALUE_KEY_LIMIT)
		{
			Fail(ctx, std::format("the value of '{}' did not change to the new one", row.label));
			return;
		}
		Press(ctx, KeyToward(Id(), value.value(), Target()));
	}

	void ChemlinkGoal::CheckSaved(KeypadContext& ctx)
	{
		const auto* const page = RowOf(Id()).page;
		const auto line = FindLineStartingWith(ctx.page, RowOf(Id()).label);
		if (!LineText(ctx.page, 0).starts_with(page->title) || !line.has_value() || IsEditing(ctx, line.value()) || (ShownValue(ctx.page, Id()) != Target()))
		{
			Wait(ctx, std::format("the new value of '{}'", RowOf(Id()).label));
			return;
		}

		m_Remaining.erase(m_Remaining.begin());
		if (m_Remaining.empty())
		{
			Enter(Phase::Leave);
			return;
		}
		if (RowOf(Id()).page == page)
		{
			Enter(Phase::SelectRow);
			return;
		}
		Press(ctx, Navigation::NavKeyCommand::Back);
		Enter(Phase::OpenPart);
	}

	void ChemlinkGoal::Leave(KeypadContext& ctx)
	{
		// Back in the editor keeps the old value, and closes a page in all other cases.
		const auto title = LineText(ctx.page, 0);
		const bool is_in_menu = IsOnChemlinkPage(ctx) || title.starts_with(ORP_PAGE.title) || title.starts_with(PH_PAGE.title);
		constexpr std::uint32_t BACK_LIMIT{ 6 };
		if (is_in_menu && (++m_KeyCount <= BACK_LIMIT))
		{
			Press(ctx, Navigation::NavKeyCommand::Back);
			return;
		}
		m_Result = m_Failed ? GoalStatus::Failed : GoalStatus::Done;
	}

}
// namespace AqualinkAutomate::Devices::OneTouch
