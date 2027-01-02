#include "heat_controller.h"

#include <algorithm>

namespace HeaterBridge
{

	bool BoostSettings::IsValid() const
	{
		const auto is_off_or_in = [](int value, int low, int high)
		{
			return (0 == value) || ((low <= value) && (value <= high));
		};

		return is_off_or_in(gas_from_set_point, 30, 40)
			&& is_off_or_in(gas_when_colder_by, 2, 15)
			&& (30 <= longest_boost_minutes) && (longest_boost_minutes <= 240)
			&& (25 <= heat_pump_limit) && (heat_pump_limit <= 32)
			&& is_off_or_in(longest_warm_up_minutes, 30, 240);
	}

	HeatController::HeatController(uint64_t now_ms) :
		m_HeatPump(now_ms),
		m_Gas(now_ms),
		m_GasHeardMs(now_ms)
	{
	}

	void HeatController::Stage::Request(bool wanted, uint64_t now_ms)
	{
		// A stop is immediate. A start waits, for the compressor and against short gas cycles.
		const bool may_change = m_IsOn || (0 == WaitMs(now_ms));
		if ((wanted != m_IsOn) && may_change)
		{
			m_IsOn = wanted;
			m_ChangedMs = now_ms;
		}
	}

	uint64_t HeatController::Stage::WaitMs(uint64_t now_ms) const
	{
		const auto elapsed = InStateFor(now_ms);
		return (m_IsOn || (elapsed >= RESTART_WAIT_MS)) ? 0 : (RESTART_WAIT_MS - elapsed);
	}

	void HeatController::CheckGasHealth(const ControllerInputs& inputs)
	{
		if (inputs.gas.responding)
		{
			m_GasHeardMs = inputs.now_ms;
		}
		else if ((inputs.now_ms - m_GasHeardMs) >= GAS_SILENT_MS)
		{
			m_GasBlockedBy |= Alert::GAS_SILENT;
		}

		if (inputs.gas.locked_out || inputs.gas.high_limit)
		{
			m_GasBlockedBy |= Alert::GAS_LOCKED_OUT;
		}
	}

	void HeatController::CheckHeatPumpHealth(const ControllerInputs& inputs, bool heat)
	{
		const int limit = m_Settings.heat_pump_limit * 10;
		if (inputs.heat_pump.at_set_point || (inputs.request.water_valid && (inputs.request.water >= limit)))
		{
			m_HeatPumpAtLimit = true;
		}
		else if (!inputs.request.water_valid || (inputs.request.water <= (limit - HEAT_PUMP_BACK_BELOW)))
		{
			m_HeatPumpAtLimit = false;
		}

		if (!heat)
		{
			m_HeatPumpFailed = false;
			return;
		}

		// A heat pump that ran and stops gets the same time to start again.
		if (inputs.heat_pump.running)
		{
			m_HeatPumpRanMs = inputs.now_ms;
		}
		const bool did_not_start = m_HeatPump.IsOn() && !inputs.heat_pump.running
			&& (m_HeatPump.InStateFor(inputs.now_ms) >= HEAT_PUMP_START_LIMIT_MS)
			&& ((inputs.now_ms - m_HeatPumpRanMs) >= HEAT_PUMP_START_LIMIT_MS);

		if (!inputs.heat_pump.running || inputs.heat_pump.refrigerant_fault)
		{
			m_HeatPumpNotRunningMs = inputs.now_ms;
		}
		const bool is_proved = (inputs.now_ms - m_HeatPumpNotRunningMs) >= HEAT_PUMP_PROVED_MS;

		// Kept until the heat pump ran well for some minutes, or the heating ends. So the gas heater
		// does not stop and start with the fault.
		m_HeatPumpFailed = (m_HeatPumpFailed && !is_proved) || inputs.heat_pump.refrigerant_fault || did_not_start;
	}

	// How fast the water really gets warmer covers cold air, wind, an open cover and a dirty heat pump.
	// The panel sends whole degrees, so the time for one degree is measured.
	void HeatController::CheckHeatPumpPace(const ControllerInputs& inputs, bool spa_heat)
	{
		const auto now_ms = inputs.now_ms;
		const auto& request = inputs.request;

		if (!spa_heat || !request.water_valid || (0 == m_Settings.longest_warm_up_minutes))
		{
			m_HeatPumpTooSlow = false;
		}

		const bool heats_alone = spa_heat && request.water_valid && inputs.heat_pump.running && !m_Gas.IsOn()
			&& ((now_ms - m_SpaActiveSinceMs) >= WATER_SETTLE_MS);
		if (!heats_alone || (request.water < m_PaceWater))
		{
			m_PaceHasStep = false;
			m_PaceStepMs = 0;
			m_PaceWater = request.water;
			m_PaceSinceMs = now_ms;
			return;
		}

		if (request.water > m_PaceWater)
		{
			const auto degrees = static_cast<uint64_t>(std::max(1, (request.water - m_PaceWater + 5) / 10));
			m_PaceStepMs = m_PaceHasStep ? ((now_ms - m_PaceSinceMs) / degrees) : 0;
			m_PaceHasStep = true;
			m_PaceWater = request.water;
			m_PaceSinceMs = now_ms;
		}

		// Gas heats above the limit in any case, so only the part below it counts.
		const int missing = std::min(request.spa_set_point, m_Settings.heat_pump_limit * 10) - request.water;
		const auto per_degree_ms = std::max(m_PaceStepMs, now_ms - m_PaceSinceMs);
		const auto needed_ms = (static_cast<uint64_t>(std::max(0, missing)) * per_degree_ms) / 10;
		const auto allowed_ms = static_cast<uint64_t>(m_Settings.longest_warm_up_minutes) * 60'000;
		if ((0 != allowed_ms) && (needed_ms > allowed_ms))
		{
			m_HeatPumpTooSlow = true;
		}
	}

	GasReason HeatController::DecideGas(const ControllerInputs& inputs, bool spa_heat)
	{
		const auto& request = inputs.request;

		// The sensor first sees water that stood in a pipe in the sun, so the cold rule waits.
		const bool spa_is_active = inputs.panel_alive && request.spa_active && request.water_valid;
		if (spa_is_active && !m_SpaIsActive)
		{
			m_SpaActiveSinceMs = inputs.now_ms;
		}
		m_SpaIsActive = spa_is_active;
		CheckHeatPumpPace(inputs, spa_heat);

		if (!spa_heat || !request.water_valid)
		{
			m_ColdBoost = false;
			return GasReason::NotNeeded;
		}

		const int missing = request.spa_set_point - request.water;
		if ((0 >= missing) || (0 == m_Settings.gas_when_colder_by))
		{
			m_ColdBoost = false;
		}
		else if (((inputs.now_ms - m_SpaActiveSinceMs) >= WATER_SETTLE_MS) && (missing >= (m_Settings.gas_when_colder_by * 10)))
		{
			m_ColdBoost = true;
		}

		if (request.water >= std::min(request.spa_set_point, HIGHEST_GAS_SET_POINT))
		{
			return GasReason::NotNeeded;
		}

		if (SpaHeater::GasOnly == m_Settings.spa_heater)
		{
			return GasReason::GasChosen;
		}

		if (m_HeatPumpAtLimit && (SpaHeater::Automatic == m_Settings.spa_heater) && (SessionChoice::NoGas != m_Choice))
		{
			return GasReason::HeatPumpLimit;
		}

		if (m_HeatPumpFailed && m_Settings.use_other_heater_on_fault && (SessionChoice::NoGas != m_Choice))
		{
			return GasReason::HeatPumpFailed;
		}

		if ((SpaHeater::HeatPumpOnly == m_Settings.spa_heater) || (SessionChoice::NoGas == m_Choice))
		{
			return GasReason::NotNeeded;
		}

		if (SessionChoice::HeatFaster == m_Choice)
		{
			return GasReason::HeatFaster;
		}

		// A panel in Fahrenheit sends 102 for 38.9 degrees C. That counts as 39.
		const int set_point_degrees = (request.spa_set_point + 5) / 10;
		if ((0 != m_Settings.gas_from_set_point) && (set_point_degrees >= m_Settings.gas_from_set_point))
		{
			return GasReason::SetPoint;
		}

		if (m_ColdBoost)
		{
			return GasReason::ColdSpa;
		}

		return m_HeatPumpTooSlow ? GasReason::SlowHeatPump : GasReason::NotNeeded;
	}

	const ControllerOutputs& HeatController::Update(const ControllerInputs& inputs)
	{
		const auto now_ms = inputs.now_ms;
		const auto& request = inputs.request;

		// Without a water temperature nothing heats. One missing value is not yet a reason to stop.
		if (request.water_valid)
		{
			m_WaterKnownMs = now_ms;
			m_WaterIsKnown = true;
		}
		else if ((now_ms - m_WaterKnownMs) >= WATER_UNKNOWN_MS)
		{
			m_WaterIsKnown = false;
		}

		const bool heat = inputs.panel_alive && !inputs.safety_stop && m_WaterIsKnown && request.heat_wanted && (request.pool_active != request.spa_active);
		const bool spa_heat = heat && request.spa_active;

		CheckGasHealth(inputs);
		CheckHeatPumpHealth(inputs, heat);

		auto reason = DecideGas(inputs, spa_heat);

		if (!spa_heat)
		{
			m_BoostTooLong = false;

			// Reaching the set point ends the request too. The choice is for the whole session.
			if (!request.spa_active || !inputs.panel_alive)
			{
				m_Choice = SessionChoice::None;
			}
		}
		else if (m_Gas.IsOn() && (m_Gas.InStateFor(now_ms) >= (static_cast<uint64_t>(m_Settings.longest_boost_minutes) * 60'000)))
		{
			m_BoostTooLong = true;
		}

		const bool gas_can_run = !m_BoostTooLong && (0 == m_GasBlockedBy);
		const bool gas_was_needed = (GasReason::NotNeeded != reason);
		if (!gas_can_run)
		{
			reason = GasReason::NotNeeded;
		}

		// With gas chosen for the spa, the heat pump rests unless it must take over.
		const bool gas_is_chosen = spa_heat && (SpaHeater::GasOnly == m_Settings.spa_heater);
		const bool heat_pump_takes_over = gas_is_chosen && !gas_can_run && !m_HeatPumpAtLimit && m_Settings.use_other_heater_on_fault;
		const bool heat_pump_wanted = heat && !m_HeatPumpAtLimit && (!gas_is_chosen || heat_pump_takes_over);

		m_HeatPump.Request(heat_pump_wanted, now_ms);
		m_Gas.Request(GasReason::NotNeeded != reason, now_ms);

		m_Outputs.heat_pump_contact = m_HeatPump.IsOn();
		m_Outputs.gas_demand = m_Gas.IsOn();
		m_Outputs.gas_cut_off_closed = inputs.panel_alive && !inputs.safety_stop && (0 == m_GasBlockedBy);
		m_Outputs.gas_set_point = m_Gas.IsOn() ? std::min(request.spa_set_point, HIGHEST_GAS_SET_POINT) : 0;
		m_Outputs.gas_reason = reason;
		m_Outputs.restart_wait_s = static_cast<uint32_t>((std::max(m_HeatPump.WaitMs(now_ms), m_Gas.WaitMs(now_ms)) + 999) / 1000);

		m_Outputs.alerts = m_GasBlockedBy;
		m_Outputs.alerts |= m_BoostTooLong ? Alert::BOOST_TOO_LONG : 0;
		m_Outputs.alerts |= inputs.heat_pump.refrigerant_fault ? Alert::HEAT_PUMP_FAULT : 0;
		m_Outputs.alerts |= (m_HeatPumpFailed && !inputs.heat_pump.refrigerant_fault && !inputs.heat_pump.running) ? Alert::HEAT_PUMP_NOT_RUNNING : 0;
		m_Outputs.alerts |= (heat_pump_takes_over || (GasReason::HeatPumpFailed == reason)) ? Alert::TAKEOVER : 0;

		const bool heat_pump_helps = heat_pump_wanted && (!m_HeatPumpFailed || inputs.heat_pump.running);
		const bool gas_helps = gas_was_needed && gas_can_run;
		m_Outputs.alerts |= (heat && !heat_pump_helps && !gas_helps) ? Alert::NO_HEAT : 0;
		m_Outputs.alerts |= (heat && m_HeatPumpAtLimit) ? Alert::HEAT_PUMP_LIMIT : 0;

		auto& report = m_Outputs.report;
		report.heating = (m_HeatPump.IsOn() && inputs.heat_pump.running) || (m_Gas.IsOn() && inputs.gas.firing);
		report.off_line = !inputs.heat_pump.responding && !inputs.gas.responding;
		report.faults = 0;
		report.faults |= (inputs.heat_pump.water_sensor_open || inputs.gas.water_sensor_open) ? JxiFault::WATER_SENSOR_OPEN : 0;
		// The panel shows this as a heater error. It is also for a heater that is silent or does not start.
		const bool gas_is_blocked = (0 != m_GasBlockedBy) && !inputs.gas.high_limit;
		const bool heat_pump_has_failed = inputs.heat_pump.refrigerant_fault || (0 != (m_Outputs.alerts & Alert::HEAT_PUMP_NOT_RUNNING));
		report.faults |= (heat_pump_has_failed || gas_is_blocked) ? JxiFault::FIELD_INTERLOCK : 0;
		report.faults |= inputs.gas.high_limit ? JxiFault::HIGH_LIMIT : 0;

		return m_Outputs;
	}

}
// namespace HeaterBridge
