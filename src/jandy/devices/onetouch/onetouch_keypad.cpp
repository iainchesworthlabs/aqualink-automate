#include <format>
#include <source_location>
#include <utility>

#include "logging/logging.h"
#include "devices/onetouch/onetouch_keypad.h"
#include "formatters/jandy_device_formatters.h"
#include "profiling/factories/profiling_unit_factory.h"

using namespace AqualinkAutomate::Logging;

namespace AqualinkAutomate::Devices::OneTouch
{

	bool KeypadContext::MoveCursorToward(uint8_t target_line)
	{
		using enum Navigation::NavKeyCommand;

		if (highlighted_line == target_line)
		{
			return true;
		}
		if (highlighted_line == Navigation::Navigator::CURSOR_LINE_NONE)
		{
			Emit(LineDown);   // establish a cursor first
			return false;
		}
		Emit((highlighted_line < target_line) ? LineDown : LineUp);
		return false;
	}

	bool OneTouchGoalRunner::TryStart(std::unique_ptr<IKeypadGoal> goal)
	{
		if (nullptr != m_ActiveGoal)
		{
			return false;   // keypad busy - one goal at a time
		}
		m_ActiveGoal = std::move(goal);
		return true;
	}

	std::optional<GoalStatus> OneTouchGoalRunner::Service(KeypadContext& ctx)
	{
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("OneTouchGoalRunner::Service", std::source_location::current());

		if (nullptr == m_ActiveGoal)
		{
			return std::nullopt;
		}

		const auto status = m_ActiveGoal->Step(ctx);
		if (GoalStatus::Running == status)
		{
			return std::nullopt;
		}

		if (GoalStatus::Done == status)
		{
			LogInfo(Channel::Devices, std::format("OneTouch ({}): {} completed", ctx.DeviceId(), m_ActiveGoal->Description()));
		}
		else
		{
			LogWarning(Channel::Devices, std::format("OneTouch ({}): {} abandoned", ctx.DeviceId(), m_ActiveGoal->Description()));
		}

		// The keypad is free again: reset the shared Navigator so the next goal starts clean.
		ctx.navigator.Reset();
		m_ActiveGoal.reset();
		return status;
	}

	void OneTouchGoalRunner::Cancel(Navigation::Navigator& navigator, const JandyDeviceType& device_id)
	{
		if (nullptr == m_ActiveGoal)
		{
			return;
		}

		LogWarning(Channel::Devices, std::format("OneTouch ({}): {} abandoned - the master stopped polling this device", device_id, m_ActiveGoal->Description()));

		navigator.Reset();
		m_ActiveGoal.reset();
	}

}
// namespace AqualinkAutomate::Devices::OneTouch
