#include "devices/onetouch/onetouch_freeze_goal.h"

#include <format>
#include <utility>

#include "devices/onetouch/onetouch_screen_reader.h"
#include "formatters/jandy_device_formatters.h"
#include "logging/logging.h"
#include "navigation/menu_model.h"

using namespace AqualinkAutomate::Logging;

namespace AqualinkAutomate::Devices::OneTouch
{

	namespace
	{
		constexpr std::string_view PAGE_TITLE{ "Freeze Protect" };
		constexpr uint8_t VALUE_LINE{ 3 };
		constexpr uint8_t HELP_LINE{ 6 };

		bool IsSystemSetup(const KeypadContext& ctx)
		{
			return LineText(ctx.page, 0) == "System Setup";
		}

		// The page with the temperature. The list of equipment has the same title.
		bool IsValuePage(const KeypadContext& ctx)
		{
			return (LineText(ctx.page, 0) == PAGE_TITLE)
				&& LineText(ctx.page, 1).empty()
				&& (LineText(ctx.page, HELP_LINE) == "Use Arrow Keys")
				&& RowHasLabel(ctx.page, VALUE_LINE, "Temp ");
		}

		bool IsEquipmentList(const KeypadContext& ctx)
		{
			return (LineText(ctx.page, 0) == PAGE_TITLE) && (LineText(ctx.page, 1) == "Devices");
		}
	}
	// unnamed namespace

	FreezeProtectionGoal::FreezeProtectionGoal(std::shared_ptr<Kernel::DataHub> data_hub, uint8_t degrees) :
		m_DataHub(std::move(data_hub)),
		m_ValueBefore((nullptr != m_DataHub) ? m_DataHub->FreezeProtectPoint() : std::nullopt),
		m_Target(degrees),
		m_Desc(std::format("set the freeze protection to {}", degrees))
	{
	}

	FreezeProtectionGoal::~FreezeProtectionGoal()
	{
		// The runner deletes a goal also when the panel stops to poll the app.
		if (m_HasChangedValue && (nullptr != m_DataHub) && m_ValueBefore.has_value())
		{
			m_DataHub->FreezeProtectPoint(m_ValueBefore.value());
		}
	}

	GoalStatus FreezeProtectionGoal::Step(KeypadContext& ctx)
	{
		if (++m_StepCount > STEP_LIMIT)
		{
			return Fail(ctx, "it took too many steps");
		}

		if ((Phase::ToSystemSetup != m_Phase) && !IsSettled(ctx))
		{
			return GoalStatus::Running;
		}

		switch (m_Phase)
		{
		case Phase::ToSystemSetup:
			return Navigate(ctx);

		case Phase::OpenPage:
			return OpenPage(ctx);

		case Phase::Editing:
			return Edit(ctx);

		case Phase::Saved:
			return LeaveList(ctx);

		case Phase::Verifying:
		default:
			return Verify(ctx);
		}
	}

	bool FreezeProtectionGoal::IsSettled(const KeypadContext& ctx)
	{
		auto screen = std::format("{}", ctx.highlighted_line);
		for (std::size_t line = 0; line < ctx.page.Size(); ++line)
		{
			screen += std::format("|{}", ctx.page[line].Text);
		}
		if (screen != m_LastScreen)
		{
			m_LastScreen = std::move(screen);
			m_QuietPolls = 0;
			m_ChangedSinceKey = true;
			return false;
		}
		return ++m_QuietPolls >= (m_ChangedSinceKey ? SETTLED_AFTER_CHANGE : SETTLED_NO_CHANGE);
	}

	void FreezeProtectionGoal::Press(KeypadContext& ctx, Navigation::NavKeyCommand key)
	{
		ctx.Emit(key);
		m_QuietPolls = 0;
		m_ChangedSinceKey = false;
	}

	GoalStatus FreezeProtectionGoal::Navigate(KeypadContext& ctx)
	{
		if (!m_Started)
		{
			ctx.navigator.NavigateTo(Navigation::PageId::SystemSetup);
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
		if (!ctx.navigator.IsSuccess())
		{
			return GoalStatus::Failed;
		}
		ctx.navigator.Reset();
		m_Phase = Phase::OpenPage;
		return GoalStatus::Running;
	}

	GoalStatus FreezeProtectionGoal::OpenPage(KeypadContext& ctx)
	{
		if (!IsSystemSetup(ctx))
		{
			return WaitOrFail(ctx, "the panel closed the System Setup page");
		}

		const auto row = FindLineStartingWith(ctx.page, PAGE_TITLE);
		if (!row.has_value())
		{
			if (++m_KeyCount > SCROLL_LIMIT)
			{
				return Fail(ctx, "the System Setup page does not have it");
			}
			Press(ctx, Navigation::NavKeyCommand::LineDown);   // further down the list
			return GoalStatus::Running;
		}

		if (ctx.highlighted_line != row.value())
		{
			if (++m_KeyCount > SCROLL_LIMIT)
			{
				return Fail(ctx, "the cursor did not go to its row");
			}
			const bool is_above = (Navigation::Navigator::CURSOR_LINE_NONE != ctx.highlighted_line) && (row.value() < ctx.highlighted_line);
			Press(ctx, is_above ? Navigation::NavKeyCommand::LineUp : Navigation::NavKeyCommand::LineDown);
		}
		else
		{
			Press(ctx, Navigation::NavKeyCommand::Select);
			m_KeyCount = 0;
			m_WaitCount = 0;
			m_Phase = Phase::Editing;
		}
		return GoalStatus::Running;
	}

	GoalStatus FreezeProtectionGoal::Edit(KeypadContext& ctx)
	{
		const auto shown = IsValuePage(ctx) ? DisplayedValue(ctx.page, VALUE_LINE) : std::nullopt;
		if (!shown.has_value())
		{
			return WaitOrFail(ctx, "the page with the temperature is not open");
		}

		if (shown == m_Target)
		{
			if (!m_HasChangedValue)
			{
				Press(ctx, Navigation::NavKeyCommand::Back);
				ctx.result_shown = true;
				return GoalStatus::Done;
			}
			Press(ctx, Navigation::NavKeyCommand::Select);
			ctx.command_sent = true;
			m_WaitCount = 0;
			m_Phase = Phase::Saved;
			return GoalStatus::Running;
		}

		if (++m_KeyCount > KEY_LIMIT)
		{
			return Fail(ctx, "the temperature did not reach its value");
		}

		m_WaitCount = 0;
		m_HasChangedValue = true;
		Press(ctx, (shown.value() < m_Target) ? Navigation::NavKeyCommand::LineUp : Navigation::NavKeyCommand::LineDown);
		return GoalStatus::Running;
	}

	GoalStatus FreezeProtectionGoal::LeaveList(KeypadContext& ctx)
	{
		if (!IsEquipmentList(ctx))
		{
			return WaitOrFail(ctx, "the panel did not go on after the change");
		}
		Press(ctx, Navigation::NavKeyCommand::Back);
		m_WaitCount = 0;
		m_Phase = Phase::Verifying;
		return GoalStatus::Running;
	}

	GoalStatus FreezeProtectionGoal::Verify(KeypadContext& ctx)
	{
		const auto shown = IsValuePage(ctx) ? DisplayedValue(ctx.page, VALUE_LINE) : std::nullopt;
		if (!shown.has_value())
		{
			return WaitOrFail(ctx, "the panel did not show the saved temperature");
		}

		m_HasChangedValue = false;   // the app has the temperature from this page
		Press(ctx, Navigation::NavKeyCommand::Back);
		ctx.result_shown = (shown == m_Target);
		return ctx.result_shown ? GoalStatus::Done : GoalStatus::Failed;
	}

	GoalStatus FreezeProtectionGoal::WaitOrFail(KeypadContext& ctx, std::string_view reason)
	{
		return (++m_WaitCount > WAIT_LIMIT) ? Fail(ctx, reason) : GoalStatus::Running;
	}

	GoalStatus FreezeProtectionGoal::Fail(KeypadContext& ctx, std::string_view reason) const
	{
		LogWarning(Channel::Devices, std::format("OneTouch ({}): Did not {}: {}", ctx.DeviceId(), m_Desc, reason));
		if (LineText(ctx.page, 0) == PAGE_TITLE)
		{
			ctx.Emit(Navigation::NavKeyCommand::Back);
		}
		return GoalStatus::Failed;
	}

}
// namespace AqualinkAutomate::Devices::OneTouch
