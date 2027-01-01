#include <array>
#include <format>
#include <source_location>
#include <utility>

#include "devices/onetouch/onetouch_goals.h"
#include "devices/onetouch/onetouch_screen_reader.h"
#include "formatters/jandy_device_formatters.h"
#include "logging/logging.h"
#include "profiling/factories/profiling_unit_factory.h"
#include "utility/panel_date_time.h"

using namespace AqualinkAutomate::Logging;

namespace AqualinkAutomate::Devices::OneTouch
{

	namespace
	{
		constexpr uint8_t DATE_LINE{ 3 };
		constexpr uint8_t TIME_LINE{ 4 };

		constexpr int FIELD_YEAR{ 2 };
		constexpr int FIELD_HOUR{ 3 };
		constexpr int FIELD_MINUTE{ 4 };

		// The values of the five fields, in the order of the editor. The hour is 0 to 23.
		using Fields = std::array<int, 5>;

		Fields ToFields(SetClockGoal::LocalMinute time)
		{
			const auto day = std::chrono::floor<std::chrono::days>(time);
			const std::chrono::year_month_day date{ day };
			const std::chrono::hh_mm_ss clock{ time - day };
			return {
				static_cast<int>(static_cast<unsigned>(date.month())),
				static_cast<int>(static_cast<unsigned>(date.day())),
				static_cast<int>(date.year()),
				static_cast<int>(clock.hours().count()),
				static_cast<int>(clock.minutes().count())
			};
		}

		bool IsSetTimePage(const KeypadContext& ctx)
		{
			return "Set Time" == LineText(ctx.page, 0);
		}

		std::optional<uint8_t> HighlightStart(const KeypadContext& ctx, uint8_t line)
		{
			const auto& range = ctx.page[line].HighlightRange;
			return range.has_value() ? std::optional{ range->Start } : std::nullopt;
		}

		// The field that the panel highlights. The separators of the text show where each one is.
		std::optional<int> HighlightedField(const KeypadContext& ctx)
		{
			constexpr std::size_t MINUTE_DIGITS{ 2 };

			const auto in_date = HighlightStart(ctx, DATE_LINE);
			const auto in_time = HighlightStart(ctx, TIME_LINE);
			if (in_date.has_value() == in_time.has_value())
			{
				return std::nullopt;
			}

			if (in_date.has_value())
			{
				const auto& text = ctx.page[DATE_LINE].Text;
				const auto first = text.find('/');
				const auto second = text.rfind('/');
				if ((std::string::npos == first) || (first == second)) { return std::nullopt; }
				if (in_date.value() < first) { return 0; }
				return (in_date.value() < second) ? 1 : FIELD_YEAR;
			}

			const auto colon = ctx.page[TIME_LINE].Text.find(':');
			if (std::string::npos == colon) { return std::nullopt; }
			if (in_time.value() < colon) { return FIELD_HOUR; }
			return (in_time.value() <= (colon + MINUTE_DIGITS)) ? std::optional{ FIELD_MINUTE } : std::nullopt;
		}

		// The key that brings the field nearer to its target. Hours and minutes go round, so the short
		// way can pass zero. Nothing shows that the date fields do that, so they do not pass their ends.
		Navigation::NavKeyCommand KeyToward(int field, int current, int target)
		{
			constexpr int HOURS{ 24 };
			constexpr int MINUTES{ 60 };

			bool is_up = current < target;
			if (field >= FIELD_HOUR)
			{
				const int wheel = (FIELD_HOUR == field) ? HOURS : MINUTES;
				is_up = ((target - current + wheel) % wheel) <= (wheel / 2);
			}
			return is_up ? Navigation::NavKeyCommand::LineUp : Navigation::NavKeyCommand::LineDown;
		}
	}
	// unnamed namespace

	SetClockGoal::SetClockGoal(std::function<std::optional<LocalMinute>()> time_now) :
		m_TimeNow(std::move(time_now))
	{
	}

	GoalStatus SetClockGoal::Step(KeypadContext& ctx)
	{
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("SetClockGoal::Step", std::source_location::current());

		if (++m_StepCount > STEP_LIMIT)
		{
			return Abandon(ctx, "it took too many steps");
		}

		switch (m_Phase)
		{
		case Phase::Navigating:
			return Navigate(ctx);

		case Phase::Editing:
			return Edit(ctx);

		case Phase::Leaving:
			if (IsSetTimePage(ctx))
			{
				return WaitOrAbandon(ctx);
			}
			if (LineText(ctx.page, 0).contains("Menu"))
			{
				ctx.Emit(Navigation::NavKeyCommand::Back);   // to the home page, which shows the clock
			}
			LogInfo(Channel::Devices, std::format("OneTouch ({}): The clock of the panel is set", ctx.DeviceId()));
			return GoalStatus::Done;
		}

		return GoalStatus::Running;
	}

	GoalStatus SetClockGoal::Navigate(KeypadContext& ctx)
	{
		if (!m_Started)
		{
			ctx.navigator.NavigateTo(Navigation::PageId::SetTime);
			m_Started = true;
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
			m_Phase = Phase::Editing;
		}
		return GoalStatus::Running;
	}

	GoalStatus SetClockGoal::Edit(KeypadContext& ctx)
	{
		if (!IsSetTimePage(ctx))
		{
			LogWarning(Channel::Devices, std::format("OneTouch ({}): The panel closed the Set Time page before the clock was set", ctx.DeviceId()));
			return GoalStatus::Failed;
		}

		const auto shown_time = Utility::ParsePanelDateTime(ctx.page[DATE_LINE].Text, ctx.page[TIME_LINE].Text);
		const auto time_now = m_TimeNow();
		const auto field = HighlightedField(ctx);
		if (!shown_time.has_value() || !time_now.has_value() || !field.has_value() || ((field.value() + 1) == m_Field))
		{
			// The page is not complete, or the highlight has not gone to the next field yet.
			return WaitOrAbandon(ctx);
		}
		if (field.value() != m_Field)
		{
			return Abandon(ctx, "the panel highlighted a different field");
		}

		const auto shown = ToFields(shown_time.value());
		const auto target = ToFields(time_now.value());
		for (int i = 0; i < m_Field; ++i)
		{
			if (shown[i] != target[i])
			{
				return Abandon(ctx, "a field that was correct is not correct now");
			}
		}

		const int current = shown[m_Field];
		if (current == target[m_Field])
		{
			ctx.Emit(Navigation::NavKeyCommand::Select);
			m_ValueAtLastKey.reset();
			m_WaitCount = 0;
			m_FieldKeys = 0;
			if (++m_Field >= FIELD_COUNT)
			{
				m_Phase = Phase::Leaving;
			}
			return GoalStatus::Running;
		}

		// Give the panel time to show the result of the last key.
		if ((m_ValueAtLastKey == current) && (++m_WaitCount < REPEAT_KEY_AFTER))
		{
			return GoalStatus::Running;
		}

		if (++m_FieldKeys > FIELD_KEY_LIMIT)
		{
			return Abandon(ctx, "a field did not reach its value");
		}

		m_WaitCount = 0;
		m_ValueAtLastKey = current;
		ctx.Emit(KeyToward(m_Field, current, target[m_Field]));
		return GoalStatus::Running;
	}

	GoalStatus SetClockGoal::WaitOrAbandon(KeypadContext& ctx)
	{
		if (++m_WaitCount > WAIT_LIMIT)
		{
			return Abandon(ctx, "the page did not continue as expected");
		}
		return GoalStatus::Running;
	}

	GoalStatus SetClockGoal::Abandon(KeypadContext& ctx, std::string_view reason) const
	{
		LogWarning(Channel::Devices, std::format("OneTouch ({}): Did not set the clock of the panel: {}", ctx.DeviceId(), reason));
		if (IsSetTimePage(ctx))
		{
			ctx.Emit(Navigation::NavKeyCommand::Back);
		}
		return GoalStatus::Failed;
	}

}
// namespace AqualinkAutomate::Devices::OneTouch
