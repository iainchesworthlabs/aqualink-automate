#include "safety_guard.h"

namespace HeaterBridge
{

	const char* Name(SafetyStop stop)
	{
		switch (stop)
		{
		case SafetyStop::ControlStalled: return "control_stalled";
		case SafetyStop::PanelSilent: return "panel_silent";
		case SafetyStop::WaterUnknown: return "water_unknown";
		case SafetyStop::WaterTooHot: return "water_too_hot";
		case SafetyStop::HeatPumpTooHot: return "heat_pump_too_hot";
		case SafetyStop::ContactStuck: return "contact_stuck";
		case SafetyStop::Restarts: return "restarts";
		case SafetyStop::None: break;
		}
		return "none";
	}

	SafetyGuard::SafetyGuard(int faulty_restarts)
	{
		if (RESTARTS_ALLOWED <= faulty_restarts)
		{
			m_Outputs.stop = SafetyStop::Restarts;
		}
	}

	void SafetyGuard::Reset()
	{
		if ((SafetyStop::ContactStuck == m_Outputs.stop) || (SafetyStop::Restarts == m_Outputs.stop))
		{
			m_Outputs.stop = SafetyStop::None;
		}
	}

	SafetyStop SafetyGuard::FindReason(const GuardInputs& inputs)
	{
		const auto now_ms = inputs.now_ms;
		const auto is_late = [now_ms](uint64_t since_ms, uint64_t limit_ms)
		{
			return (now_ms > since_ms) && ((now_ms - since_ms) > limit_ms);
		};

		// The level of the contacts before this check must be what the last check asked for.
		const bool is_stuck = (inputs.heat_pump_is_closed && !m_Outputs.heat_pump_contact) || (inputs.gas_is_closed && !m_Outputs.gas_contact);
		if (!is_stuck)
		{
			m_ContactsGoodMs = now_ms;
		}
		if (is_late(m_ContactsGoodMs, CONTACT_LIMIT_MS))
		{
			return SafetyStop::ContactStuck;
		}

		const bool heats = inputs.heat_pump_wanted || inputs.gas_wanted;
		const bool water_is_known = inputs.water_valid && (LOWEST_WATER <= inputs.water) && (inputs.water <= 600);
		if (water_is_known || !heats)
		{
			m_WaterKnownMs = now_ms;
		}

		if (is_late(inputs.control_ran_ms, CONTROL_LIMIT_MS))
		{
			return SafetyStop::ControlStalled;
		}
		if (!heats && !inputs.gas_permitted)
		{
			return SafetyStop::None;
		}
		if (!inputs.has_answered || is_late(inputs.last_answer_ms, PANEL_LIMIT_MS))
		{
			return SafetyStop::PanelSilent;
		}
		if (is_late(m_WaterKnownMs, WATER_UNKNOWN_LIMIT_MS))
		{
			return SafetyStop::WaterUnknown;
		}
		if (heats && water_is_known && (HIGHEST_WATER <= inputs.water))
		{
			return SafetyStop::WaterTooHot;
		}
		if (inputs.heat_pump_wanted && water_is_known && (HIGHEST_HEAT_PUMP_WATER <= inputs.water))
		{
			return SafetyStop::HeatPumpTooHot;
		}
		return SafetyStop::None;
	}

	const GuardOutputs& SafetyGuard::Check(const GuardInputs& inputs)
	{
		const auto reason = FindReason(inputs);

		const bool needs_a_person = (SafetyStop::ContactStuck == m_Outputs.stop) || (SafetyStop::Restarts == m_Outputs.stop);
		const bool all_off = !inputs.heat_pump_wanted && !inputs.gas_wanted && !inputs.gas_permitted;
		if (!needs_a_person)
		{
			// A stop lasts until the rules have switched everything off themselves. A contact can
			// therefore not close again on the old request, and the normal wait before a start applies.
			if ((SafetyStop::None != reason) || (all_off && (SafetyStop::None != m_Outputs.stop)))
			{
				m_Outputs.stop = reason;
			}
		}

		const bool is_good = (SafetyStop::None == m_Outputs.stop);
		m_Outputs.heat_pump_contact = is_good && inputs.heat_pump_wanted;
		m_Outputs.gas_contact = is_good && inputs.gas_permitted;
		m_Outputs.watchdog_pulse = is_good ? !m_Outputs.watchdog_pulse : m_Outputs.watchdog_pulse;
		return m_Outputs;
	}

}
// namespace HeaterBridge
