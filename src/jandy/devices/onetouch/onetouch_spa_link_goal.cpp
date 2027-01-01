#include <algorithm>
#include <format>
#include <iterator>
#include <source_location>
#include <utility>

#include "devices/onetouch/onetouch_screen_reader.h"
#include "devices/onetouch/onetouch_spa_link_goal.h"
#include "formatters/jandy_device_formatters.h"
#include "logging/logging.h"
#include "navigation/menu_model.h"
#include "profiling/factories/profiling_unit_factory.h"
#include "utility/spa_switch_assignment.h"

using namespace AqualinkAutomate::Logging;

namespace AqualinkAutomate::Devices::OneTouch
{

	namespace
	{
		constexpr std::string_view FIRST_FUNCTION{ "Filter Pump" };

		bool IsButtonList(const KeypadContext& ctx)
		{
			return LineText(ctx.page, 0).starts_with("Spa-Link") && LineText(ctx.page, 1).contains("Button Setup");
		}

		std::optional<std::uint8_t> ButtonAtCursor(const KeypadContext& ctx)
		{
			const auto row = Utility::ParseSpaLinkAssignmentLine(LineText(ctx.page, ctx.highlighted_line));
			return row.has_value() ? std::optional{ row->button_number } : std::nullopt;
		}

		std::string DescribeScreen(const KeypadContext& ctx)
		{
			std::string text = std::format("cursor {}", ctx.highlighted_line);
			for (std::size_t line = 0; line < ctx.page.Size(); ++line)
			{
				text += std::format(" | {}", LineText(ctx.page, line));
			}
			return text;
		}

		std::string DescribeGoal(const std::map<std::uint8_t, std::string>& changes)
		{
			if (changes.empty())
			{
				return "read the Spa Link buttons";
			}

			std::string text{ "change the Spa Link buttons:" };
			for (const auto& [button, function] : changes)
			{
				text += std::format(" {} -> '{}'", button, function);
			}
			return text;
		}
	}
	// unnamed namespace

	//=========================================================================
	// The list of functions
	//=========================================================================

	FunctionRing FunctionRing::FromCircle(std::vector<std::string> names)
	{
		// Two reads can start at different entries, but the numbers must be the same. So start at the
		// function that the panel shows first, or at a different name that occurs one time.
		auto start = names.end();
		for (auto name = names.begin(); name != names.end(); ++name)
		{
			if (1 != std::ranges::count(names, *name))
			{
				continue;
			}
			if (EqualsCaseInsensitive(*name, FIRST_FUNCTION))
			{
				start = name;
				break;
			}
			if ((names.end() == start) || (*name < *start))
			{
				start = name;
			}
		}
		if (names.end() != start)
		{
			std::ranges::rotate(names, start);
		}

		FunctionRing ring;
		std::map<std::string, int> seen;
		for (const auto& name : names)
		{
			const auto number = ++seen[name];
			ring.m_Labels.push_back((1 == std::ranges::count(names, name)) ? name : std::format("{} ({})", name, number));
		}
		ring.m_Names = std::move(names);
		return ring;
	}

	FunctionRing FunctionRing::FromLabels(std::vector<std::string> labels)
	{
		FunctionRing ring;
		for (const auto& label : labels)
		{
			ring.m_Names.emplace_back(Kernel::SpaLink::WithoutNumber(label));
		}
		ring.m_Labels = std::move(labels);
		return ring;
	}

	std::optional<std::size_t> FunctionRing::Find(std::string_view label) const
	{
		const auto found = std::ranges::find(m_Labels, label);
		return (m_Labels.end() == found) ? std::nullopt : std::optional{ static_cast<std::size_t>(found - m_Labels.begin()) };
	}

	std::vector<std::size_t> FunctionRing::WithName(std::string_view name) const
	{
		std::vector<std::size_t> found;
		for (std::size_t index = 0; index < m_Names.size(); ++index)
		{
			if (EqualsCaseInsensitive(m_Names[index], name))
			{
				found.push_back(index);
			}
		}
		return found;
	}

	std::optional<std::size_t> FunctionRing::FindSequence(const std::vector<std::string>& names) const
	{
		std::optional<std::size_t> found;
		for (std::size_t start = 0; start < m_Names.size(); ++start)
		{
			bool is_equal{ !names.empty() };
			for (std::size_t step = 0; is_equal && (step < names.size()); ++step)
			{
				is_equal = EqualsCaseInsensitive(m_Names[(start + step) % m_Names.size()], names[step]);
			}
			if (is_equal && found.has_value())
			{
				return std::nullopt;
			}
			if (is_equal)
			{
				found = start;
			}
		}
		return found;
	}

	//=========================================================================
	// The goal
	//=========================================================================

	SpaLinkGoal::SpaLinkGoal(std::shared_ptr<Kernel::DataHub> data_hub, std::map<std::uint8_t, std::string> changes) :
		m_DataHub(std::move(data_hub)),
		m_Changes(std::move(changes)),
		m_Desc(DescribeGoal(m_Changes))
	{
		if (!m_Changes.empty())
		{
			m_Ring = FunctionRing::FromLabels(State().Functions);
			for (const auto& [button, function] : m_Changes)
			{
				m_ButtonsToOpen.push_back(button);
			}
		}

		State().Activity = m_Changes.empty() ? Kernel::SpaLink::Activities::Reading : Kernel::SpaLink::Activities::Writing;
		State().Requested = m_Changes;
	}

	SpaLinkGoal::~SpaLinkGoal()
	{
		// The runner deletes a goal also when the panel stops to poll the app.
		if (!m_Finished)
		{
			State().Activity = Kernel::SpaLink::Activities::Failed;
		}
	}

	GoalStatus SpaLinkGoal::Step(KeypadContext& ctx)
	{
		if (++m_StepCount > STEP_LIMIT)
		{
			return Fail(ctx, "it took too long");
		}

		const auto status = StepPhase(ctx);
		if (GoalStatus::Done == status)
		{
			m_Finished = true;
			State().Activity = Kernel::SpaLink::Activities::Done;
			State().Requested.clear();
		}
		return status.value_or(GoalStatus::Running);
	}

	std::optional<GoalStatus> SpaLinkGoal::StepPhase(KeypadContext& ctx)
	{
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("SpaLinkGoal::StepPhase", std::source_location::current());

		if (Phase::ToSystemSetup == m_Phase)
		{
			return GoToSystemSetup(ctx);
		}

		if (!IsSettled(ctx))
		{
			return std::nullopt;
		}

		switch (m_Phase)
		{
		case Phase::OpenSpaLink:   return OpenSpaLink(ctx);
		case Phase::PassCountPage: return PassCountPage(ctx);
		case Phase::ReadList:      return ReadList(ctx);
		case Phase::OpenButton:    return OpenButton(ctx);
		case Phase::ReadFunctions: return ReadFunctions(ctx);
		case Phase::GoToFunction:  return GoToFunction(ctx);
		case Phase::ClosePage:     return ClosePage(ctx);
		default:                   return Leave(ctx);
		}
	}

	bool SpaLinkGoal::IsSettled(const KeypadContext& ctx)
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

	void SpaLinkGoal::Press(KeypadContext& ctx, Navigation::NavKeyCommand key)
	{
		ctx.Emit(key);
		m_QuietPolls = 0;
		m_ChangedSinceKey = false;
	}

	void SpaLinkGoal::Enter(Phase phase)
	{
		m_Phase = phase;
		m_WaitCount = 0;
		m_KeyCount = 0;
	}

	std::optional<GoalStatus> SpaLinkGoal::Wait(const KeypadContext& ctx, std::string_view what)
	{
		if (++m_WaitCount > WAIT_LIMIT)
		{
			return Fail(ctx, std::format("the panel did not show {}", what));
		}
		return std::nullopt;
	}

	GoalStatus SpaLinkGoal::Fail(const KeypadContext& ctx, std::string_view reason) const
	{
		LogWarning(Channel::Devices, std::format("OneTouch ({}): Cannot {}: {}. Screen: {}", ctx.DeviceId(), m_Desc, reason, DescribeScreen(ctx)));
		return GoalStatus::Failed;
	}

	std::optional<GoalStatus> SpaLinkGoal::GoToSystemSetup(KeypadContext& ctx)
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
			return std::nullopt;
		}
		if (!ctx.navigator.IsSuccess())
		{
			return Fail(ctx, "the System Setup menu did not open");
		}

		ctx.navigator.Reset();
		Enter(Phase::OpenSpaLink);
		return std::nullopt;
	}

	std::optional<GoalStatus> SpaLinkGoal::OpenSpaLink(KeypadContext& ctx)
	{
		if (LineText(ctx.page, 0) != "System Setup")
		{
			return Wait(ctx, "the System Setup menu");
		}

		const auto line = FindLineStartingWith(ctx.page, "Spa Link");
		if (line.has_value() && (line.value() == ctx.highlighted_line))
		{
			Press(ctx, Navigation::NavKeyCommand::Select);
			Enter(Phase::PassCountPage);
			return std::nullopt;
		}

		if (++m_KeyCount > KEY_LIMIT)
		{
			return Fail(ctx, "the System Setup menu has no 'Spa Link'");
		}
		const bool is_above = line.has_value() && (Navigation::Navigator::CURSOR_LINE_NONE != ctx.highlighted_line) && (line.value() < ctx.highlighted_line);
		Press(ctx, is_above ? Navigation::NavKeyCommand::LineUp : Navigation::NavKeyCommand::LineDown);
		return std::nullopt;
	}

	std::optional<GoalStatus> SpaLinkGoal::PassCountPage(KeypadContext& ctx)
	{
		// The cursor is on the number that the panel has now. An arrow key would change it.
		if ((LineText(ctx.page, 0) != "Spa Link") || (LineText(ctx.page, 1) != "Setup") || (LineText(ctx.page, ctx.highlighted_line) != "1"))
		{
			return Wait(ctx, "the page with one Spa Link");
		}

		Press(ctx, Navigation::NavKeyCommand::Select);
		Enter(Phase::ReadList);
		return std::nullopt;
	}

	void SpaLinkGoal::NoteButtons(const KeypadContext& ctx)
	{
		for (std::size_t line = 0; line < ctx.page.Size(); ++line)
		{
			if (const auto row = Utility::ParseSpaLinkAssignmentLine(LineText(ctx.page, line)); row.has_value())
			{
				m_Rows[row->button_number] = row->function;
				if (m_Changes.empty())
				{
					// Somebody can have changed the button on the panel, so an old number can be wrong.
					State().Buttons[row->button_number] = row->function;
				}
				else
				{
					State().SeeRow(row->button_number, row->function);
				}
			}
		}
	}

	std::optional<GoalStatus> SpaLinkGoal::ReadList(KeypadContext& ctx)
	{
		if (!IsButtonList(ctx))
		{
			return Wait(ctx, "the list of buttons");
		}

		NoteButtons(ctx);
		if (Kernel::SpaLink::BUTTON_COUNT == m_Rows.size())
		{
			if (m_Changes.empty())
			{
				m_ButtonsToOpen = { 1 };   // each button has the same list of functions
			}
			Enter(Phase::OpenButton);
			return OpenButton(ctx);
		}

		if (++m_KeyCount > KEY_LIMIT)
		{
			return Fail(ctx, "the list does not have eight buttons");
		}
		Press(ctx, Navigation::NavKeyCommand::LineDown);
		return std::nullopt;
	}

	std::optional<GoalStatus> SpaLinkGoal::OpenButton(KeypadContext& ctx)
	{
		if (m_ButtonsToOpen.empty())
		{
			Press(ctx, Navigation::NavKeyCommand::Back);
			Enter(Phase::Leave);
			return std::nullopt;
		}
		if (!IsButtonList(ctx))
		{
			return Wait(ctx, "the list of buttons");
		}

		const auto button = m_ButtonsToOpen.front();
		const auto here = ButtonAtCursor(ctx);
		if (here == button)
		{
			Press(ctx, Navigation::NavKeyCommand::Select);
			Enter(m_Changes.empty() ? Phase::ReadFunctions : Phase::GoToFunction);
			return std::nullopt;
		}

		if (++m_KeyCount > KEY_LIMIT)
		{
			return Fail(ctx, std::format("the list has no button {}", button));
		}
		Press(ctx, (here.has_value() && (button < here.value())) ? Navigation::NavKeyCommand::LineUp : Navigation::NavKeyCommand::LineDown);
		return std::nullopt;
	}

	bool SpaLinkGoal::IsFunctionPage(const KeypadContext& ctx) const
	{
		// No recording of a real panel shows this page, so all of it must agree before a key goes out.
		return (LineText(ctx.page, 0) == "Spa Link")
			&& (LineText(ctx.page, 1) == std::format("Button {}", m_ButtonsToOpen.front()))
			&& (ctx.highlighted_line >= FIRST_LINE) && (ctx.highlighted_line <= LAST_LINE)
			&& !LineText(ctx.page, ctx.highlighted_line).empty();
	}

	std::optional<GoalStatus> SpaLinkGoal::ReadFunctions(KeypadContext& ctx)
	{
		if (!IsFunctionPage(ctx))
		{
			return Wait(ctx, std::format("the function page of button {}", m_ButtonsToOpen.front()));
		}

		// The cursor or the lines move with each key. If they did not, the key had no effect.
		if (m_ChangedSinceKey)
		{
			m_Circle.push_back(LineText(ctx.page, ctx.highlighted_line));
			m_WaitCount = 0;
		}
		else if (const auto status = Wait(ctx, "the next function"); status.has_value())
		{
			return status;
		}

		// The names repeat, so one name that comes back is not the end of the list. Two equal halves are.
		const auto half = static_cast<std::ptrdiff_t>(m_Circle.size() / 2);
		if ((0 == (m_Circle.size() % 2)) && (half >= static_cast<std::ptrdiff_t>(MINIMUM_CIRCLE))
			&& std::ranges::equal(m_Circle.begin(), m_Circle.begin() + half, m_Circle.begin() + half, m_Circle.end()))
		{
			m_Circle.resize(m_Circle.size() / 2);
			State().Functions = FunctionRing::FromCircle(std::move(m_Circle)).Labels();
			Press(ctx, Navigation::NavKeyCommand::Back);
			Enter(Phase::ClosePage);
			return std::nullopt;
		}

		if (m_Circle.size() > (2 * MAXIMUM_CIRCLE))
		{
			return Fail(ctx, "the list of functions has no end");
		}
		Press(ctx, Navigation::NavKeyCommand::LineDown);
		return std::nullopt;
	}

	std::optional<GoalStatus> SpaLinkGoal::GoToFunction(KeypadContext& ctx)
	{
		const auto button = m_ButtonsToOpen.front();
		if (!IsFunctionPage(ctx))
		{
			return Wait(ctx, std::format("the function page of button {}", button));
		}

		// All the names on the screen together tell the position, also between equal names. The app does
		// not count its keys, so a lost key cannot select a wrong function.
		std::vector<std::string> names;
		for (std::size_t line = FIRST_LINE; (line <= LAST_LINE) && !LineText(ctx.page, line).empty(); ++line)
		{
			names.push_back(LineText(ctx.page, line));
		}
		const auto top = m_Ring.FindSequence(names);
		const auto target = m_Ring.Find(m_Changes.at(button));
		if (!top.has_value() || !target.has_value())
		{
			return Fail(ctx, "the list of functions is different now. Read the buttons again");
		}

		const auto position = (top.value() + ctx.highlighted_line - FIRST_LINE) % m_Ring.Size();
		if (position == target.value())
		{
			Press(ctx, Navigation::NavKeyCommand::Select);
			Enter(Phase::ClosePage);
			return std::nullopt;
		}

		if (++m_KeyCount > (2 * m_Ring.Size()))
		{
			return Fail(ctx, std::format("the cursor did not get to '{}'", m_Changes.at(button)));
		}
		const auto down = (target.value() + m_Ring.Size() - position) % m_Ring.Size();
		Press(ctx, (down <= (m_Ring.Size() / 2)) ? Navigation::NavKeyCommand::LineDown : Navigation::NavKeyCommand::LineUp);
		return std::nullopt;
	}

	std::optional<GoalStatus> SpaLinkGoal::ClosePage(KeypadContext& ctx)
	{
		if (!IsButtonList(ctx))
		{
			return Wait(ctx, "the list of buttons after the function page");
		}

		const auto button = m_ButtonsToOpen.front();
		NoteButtons(ctx);

		if (const auto change = m_Changes.find(button); m_Changes.end() != change)
		{
			const auto name = Kernel::SpaLink::WithoutNumber(change->second);
			if (!EqualsCaseInsensitive(m_Rows[button], name))
			{
				return Fail(ctx, std::format("button {} has '{}' and not '{}'", button, m_Rows[button], name));
			}
			// The row has only the name. The number is known because the app selected the function.
			State().Buttons[button] = change->second;
		}

		m_ButtonsToOpen.erase(m_ButtonsToOpen.begin());
		Enter(Phase::OpenButton);
		return OpenButton(ctx);
	}

	std::optional<GoalStatus> SpaLinkGoal::Leave(KeypadContext& ctx)
	{
		// All the work is done, so a page that stays open is not a failure.
		if ((LineText(ctx.page, 0) == "System Setup") || Wait(ctx, "the System Setup menu").has_value())
		{
			return GoalStatus::Done;
		}
		return std::nullopt;
	}

}
// namespace AqualinkAutomate::Devices::OneTouch
