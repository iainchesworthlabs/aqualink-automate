#include <algorithm>

#include "kernel/temperature_check_detector.h"

namespace AqualinkAutomate::Kernel
{

	namespace
	{
		bool IsWithin(const std::optional<TemperatureCheckDetector::TimePoint>& event, std::chrono::seconds limit, TemperatureCheckDetector::TimePoint now)
		{
			return event.has_value() && ((now - event.value()) <= limit);
		}
	}
	// anonymous namespace

	void TemperatureCheckDetector::Update(const PanelState& state, TimePoint now)
	{
		if ((false == m_IsNormalMode) && state.IsNormalMode)
		{
			m_NormalModeSince = now;
		}
		m_IsNormalMode = state.IsNormalMode;

		for (const auto& [id, is_enabled] : state.EnabledHeaters)
		{
			const auto [known, is_new] = m_EnabledHeaters.try_emplace(id, is_enabled);
			if (!is_new && !known->second && is_enabled)
			{
				m_HeaterEnabledAt = now;
			}
			known->second = is_enabled;
		}

		if (!state.IsPumpOn.has_value())
		{
			return;
		}

		if (!state.IsPumpOn.value())
		{
			if (true == m_IsPumpOn)
			{
				m_PumpStoppedAt = now;
			}
			m_CheckStartedAt.reset();
		}
		else if ((false == m_IsPumpOn) && IsStartOfCheck(state, now))
		{
			m_CheckStartedAt = now;
		}
		m_IsPumpOn = state.IsPumpOn;

		if (state.IsSpaMode || !state.IsNormalMode)
		{
			m_CheckStartedAt.reset();
		}
	}

	void TemperatureCheckDetector::NotePumpCommand(TimePoint now)
	{
		m_PumpCommandedAt = now;
		m_CheckStartedAt.reset();
	}

	bool TemperatureCheckDetector::IsInProgress(TimePoint now) const
	{
		return IsWithin(m_CheckStartedAt, MAXIMUM_DURATION, now);
	}

	bool TemperatureCheckDetector::IsStartOfCheck(const PanelState& state, TimePoint now) const
	{
		const bool is_heater_enabled = std::ranges::any_of(state.EnabledHeaters, [](const auto& heater) { return heater.second; });
		if (!is_heater_enabled || IsWithin(m_PumpCommandedAt, COMMAND_LIMIT, now))
		{
			return false;
		}

		const bool is_hourly = m_PumpStoppedAt.has_value()
			&& (std::chrono::abs((now - m_PumpStoppedAt.value()) - INTERVAL) <= INTERVAL_TOLERANCE);
		const bool is_first_of_day = state.TimeOfDay.has_value()
			&& (std::chrono::abs(state.TimeOfDay.value() - FIRST_OF_DAY) <= FIRST_OF_DAY_TOLERANCE);

		return is_hourly
			|| is_first_of_day
			|| IsWithin(m_HeaterEnabledAt, START_DELAY_LIMIT, now)
			|| IsWithin(m_NormalModeSince, START_DELAY_LIMIT, now);
	}

}
// namespace AqualinkAutomate::Kernel
