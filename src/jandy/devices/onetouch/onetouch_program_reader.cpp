#include <algorithm>
#include <format>
#include <source_location>
#include <utility>

#include "logging/logging.h"
#include "devices/onetouch/onetouch_program_reader.h"
#include "devices/onetouch/onetouch_schedule_parser.h"
#include "devices/onetouch/onetouch_screen_reader.h"
#include "formatters/jandy_device_formatters.h"
#include "navigation/navigator.h"
#include "profiling/factories/profiling_unit_factory.h"

using namespace AqualinkAutomate::Logging;

namespace AqualinkAutomate::Devices::OneTouch
{

	bool IsProgramListPage(const Utility::ScreenDataPage& page)
	{
		return EqualsCaseInsensitive(LineText(page, 0), "Program");
	}

	std::string ProgramListGroup(const Utility::ScreenDataPage& page)
	{
		constexpr std::string_view PREFIX{ "Group " };

		auto group = LineText(page, PROGRAM_LIST_GROUP_ROW);
		if (group.starts_with(PREFIX))
		{
			group.erase(0, PREFIX.size());
		}
		return group;
	}

	ProgramReadGoal::ProgramReadGoal(std::function<void(const ProgramList&)> on_complete) :
		m_OnComplete(std::move(on_complete))
	{
	}

	std::string ProgramReadGoal::Label(const KeypadContext& ctx)
	{
		const bool on_entry = (PROGRAM_LIST_FIRST_ROW <= ctx.highlighted_line) && (ctx.highlighted_line <= PROGRAM_LIST_LAST_ROW);
		return on_entry ? LineText(ctx.page, ctx.highlighted_line) : std::string{};
	}

	std::vector<std::string> ProgramReadGoal::Rows(const KeypadContext& ctx)
	{
		std::vector<std::string> rows;
		for (uint8_t row = PROGRAM_LIST_FIRST_ROW; row <= PROGRAM_LIST_LAST_ROW; ++row)
		{
			rows.push_back(LineText(ctx.page, row));
		}
		return rows;
	}

	void ProgramReadGoal::Press(KeypadContext& ctx, Navigation::NavKeyCommand key, Phase next)
	{
		ctx.Emit(key);
		m_LastKey = key;
		m_Phase = next;
		m_WaitCount = 0;
		m_RepeatCount = 0;
	}

	bool ProgramReadGoal::KeepWaiting(KeypadContext& ctx, bool may_repeat)
	{
		if (++m_WaitCount < REPEAT_KEY_AFTER)
		{
			return true;
		}

		m_WaitCount = 0;
		if (++m_RepeatCount > MAX_REPEATS)
		{
			return false;
		}
		if (may_repeat && m_LastKey.has_value())
		{
			ctx.Emit(m_LastKey.value());
		}
		return true;
	}

	GoalStatus ProgramReadGoal::Navigate(KeypadContext& ctx, Navigation::PageId destination, Phase next)
	{
		if (!m_Navigating)
		{
			ctx.navigator.NavigateTo(destination);
			m_Navigating = true;
		}

		if (auto key = ctx.navigator.OnPageUpdate(ctx.page, ctx.highlighted_line); key.has_value())
		{
			ctx.Emit(key.value());
		}

		if (!ctx.navigator.IsComplete())
		{
			return GoalStatus::Running;
		}
		if (!ctx.navigator.IsSuccess())
		{
			return GoalStatus::Failed;
		}

		ctx.navigator.Reset();
		m_Navigating = false;
		m_WaitCount = 0;
		m_RepeatCount = 0;
		m_LastKey.reset();
		m_Phase = next;
		return GoalStatus::Running;
	}

	GoalStatus ProgramReadGoal::OpenEntry(KeypadContext& ctx)
	{
		const auto label = Label(ctx);
		if (!IsProgramListPage(ctx.page) || label.empty())
		{
			return KeepWaiting(ctx, false) ? GoalStatus::Running : GoalStatus::Failed;
		}

		// The list starts again after its last entry. The first one is the filter pump, whose name
		// no other equipment has.
		if (!m_Visited.empty() && (label == m_Visited.front()))
		{
			return Complete();
		}
		if (m_Visited.size() >= MAX_ENTRIES)
		{
			LogWarning(Channel::Devices, [&ctx]() { return std::format("OneTouch ({}): the Program list did not end after {} entries", ctx.DeviceId(), MAX_ENTRIES); });
			return GoalStatus::Failed;
		}

		if (std::ranges::find(m_Visited, label) != m_Visited.end())
		{
			m_Result.duplicate_targets.insert(label);
		}
		m_Visited.push_back(label);
		m_Result.group = ProgramListGroup(ctx.page);
		m_Row = ctx.highlighted_line;
		m_Rows = Rows(ctx);

		Press(ctx, Navigation::NavKeyCommand::Select, Phase::ReadProgram);
		return GoalStatus::Running;
	}

	GoalStatus ProgramReadGoal::ReadProgram(KeypadContext& ctx)
	{
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("ProgramReadGoal::ReadProgram", std::source_location::current());

		if (IsProgramListPage(ctx.page))
		{
			return KeepWaiting(ctx, true) ? GoalStatus::Running : GoalStatus::Failed;
		}

		if (EqualsCaseInsensitive(LineText(ctx.page, 0), m_Visited.back()))
		{
			if (IsNoProgramsPage(ctx.page))
			{
				Press(ctx, Navigation::NavKeyCommand::Back, Phase::BackOnList);
				return GoalStatus::Running;
			}

			int index = 1;
			int count = 1;
			if (auto program = ParseProgramDetailPage(ctx.page, &index, &count); program.has_value())
			{
				m_Result.programs.push_back(std::move(program.value()));
				if (count > 1)
				{
					m_Result.unread += count - 1;
					LogWarning(Channel::Devices, [this, &ctx, &count]() { return std::format("OneTouch ({}): '{}' has {} programs; the app can read only the first one", ctx.DeviceId(), m_Visited.back(), count); });
				}
				Press(ctx, Navigation::NavKeyCommand::Back, Phase::BackOnList);
				return GoalStatus::Running;
			}
		}

		return KeepWaiting(ctx, false) ? GoalStatus::Running : GoalStatus::Failed;
	}

	GoalStatus ProgramReadGoal::BackOnList(KeypadContext& ctx)
	{
		// Repeat Back only while the program page is still up: on the list it would leave the menu.
		if (!IsProgramListPage(ctx.page))
		{
			const bool still_open = EqualsCaseInsensitive(LineText(ctx.page, 0), m_Visited.back());
			return KeepWaiting(ctx, still_open) ? GoalStatus::Running : GoalStatus::Failed;
		}

		// The list comes back as it was. If it did not, the position in it is lost.
		if ((ctx.highlighted_line != m_Row) || (Rows(ctx) != m_Rows))
		{
			return KeepWaiting(ctx, false) ? GoalStatus::Running : GoalStatus::Failed;
		}

		Press(ctx, Navigation::NavKeyCommand::LineDown, Phase::NextEntry);
		return GoalStatus::Running;
	}

	GoalStatus ProgramReadGoal::NextEntry(KeypadContext& ctx)
	{
		const bool moved = (ctx.highlighted_line != m_Row) || (Rows(ctx) != m_Rows);
		if (IsProgramListPage(ctx.page) && moved)
		{
			m_WaitCount = 0;
			m_RepeatCount = 0;
			m_Phase = Phase::OpenEntry;
			return OpenEntry(ctx);
		}

		if (KeepWaiting(ctx, IsProgramListPage(ctx.page)))
		{
			return GoalStatus::Running;
		}

		// The cursor stays where it is: a short list that stops at its last entry.
		return IsProgramListPage(ctx.page) ? Complete() : GoalStatus::Failed;
	}

	GoalStatus ProgramReadGoal::Complete()
	{
		if (m_OnComplete)
		{
			m_OnComplete(m_Result);
		}
		return GoalStatus::Done;
	}

	GoalStatus ProgramReadGoal::Step(KeypadContext& ctx)
	{
		if (++m_StepCount > STEP_LIMIT)
		{
			LogWarning(Channel::Devices, [&ctx]() { return std::format("OneTouch ({}): reading the controller programs exceeded {} steps", ctx.DeviceId(), STEP_LIMIT); });
			return GoalStatus::Failed;
		}

		switch (m_Phase)
		{
		case Phase::ToMenu:      return Navigate(ctx, Navigation::PageId::MenuHelp, Phase::ToList);
		case Phase::ToList:      return Navigate(ctx, Navigation::PageId::Program, Phase::OpenEntry);
		case Phase::OpenEntry:   return OpenEntry(ctx);
		case Phase::ReadProgram: return ReadProgram(ctx);
		case Phase::BackOnList:  return BackOnList(ctx);
		case Phase::NextEntry:   return NextEntry(ctx);
		}
		return GoalStatus::Failed;
	}

}
// namespace AqualinkAutomate::Devices::OneTouch
