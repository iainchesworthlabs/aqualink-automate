#include "mock_heaters.h"

namespace HeaterBridge
{

	namespace
	{
		// 150 litres per minute, the smallest flow in the HX70 manual.
		constexpr float WATER_W_PER_DEGREE{ 2.5F * 4'186.0F };
	}

	void MockHeatPump::Update(bool contact_closed, bool water_flows, float water_in, uint64_t now_ms)
	{
		if (m_Running)
		{
			m_RunMs += now_ms - m_LastMs;
		}
		m_LastMs = now_ms;
		m_WaterIn = water_in;

		const bool may_run = contact_closed && water_flows && (water_in < m_OwnSetPoint) && (Fault::DoesNotStart != m_Fault) && (Fault::LowRefrigerant != m_Fault);
		if (!may_run)
		{
			m_Waiting = false;
			m_Running = false;
			return;
		}

		if (!m_Running && !m_Waiting)
		{
			m_Waiting = true;
			m_WaitingSinceMs = now_ms;
		}

		if (m_Waiting && ((now_ms - m_WaitingSinceMs) >= START_DELAY_MS))
		{
			m_Waiting = false;
			m_Running = true;
			++m_Starts;
		}
	}

	HeatPumpReading MockHeatPump::Reading() const
	{
		HeatPumpReading reading;
		reading.responding = (Fault::NoData != m_Fault);
		reading.running = reading.responding && m_Running;
		reading.water_sensor_open = (Fault::WaterSensorOpen == m_Fault);
		reading.refrigerant_fault = (Fault::LowRefrigerant == m_Fault);
		reading.at_set_point = reading.responding && !m_Running && (m_WaterIn >= m_OwnSetPoint);
		return reading;
	}

	float MockHeatPump::WaterOut() const
	{
		return m_WaterIn + (HeatW() / WATER_W_PER_DEGREE);
	}

	void MockGasHeater::Enter(State state, uint64_t now_ms)
	{
		m_State = state;
		m_SinceMs = now_ms;
	}

	void MockGasHeater::InjectFault(Fault fault)
	{
		// Clearing the fault is the reset button of the heater.
		if ((Fault::None == fault) && (State::Lockout == m_State))
		{
			m_State = State::Off;
			m_Tries = 0;
		}
		m_Fault = fault;
	}

	void MockGasHeater::Update(bool demand, int set_point_tenths, bool cut_off_closed, bool water_flows, float water_in, uint64_t now_ms)
	{
		m_WaterIn = water_in;

		const bool wanted = demand && cut_off_closed && water_flows && ((water_in * 10.0F) < static_cast<float>(set_point_tenths));
		const auto elapsed = now_ms - m_SinceMs;

		if ((Fault::HighLimit == m_Fault) && (State::Firing == m_State))
		{
			Enter(State::Lockout, now_ms);
			return;
		}

		switch (m_State)
		{
		case State::Off:
			if (wanted)
			{
				m_Tries = 0;
				Enter(State::Purge, now_ms);
			}
			break;

		case State::Purge:
			if (!wanted)
			{
				Enter(State::FanCooldown, now_ms);
			}
			else if (elapsed >= PURGE_MS)
			{
				++m_Tries;
				Enter(State::Ignition, now_ms);
			}
			break;

		case State::Ignition:
			if (!wanted)
			{
				Enter(State::FanCooldown, now_ms);
			}
			else if (elapsed >= IGNITION_MS)
			{
				if (Fault::NoIgnition != m_Fault)
				{
					++m_Ignitions;
					Enter(State::Firing, now_ms);
				}
				else
				{
					Enter((m_Tries < IGNITION_TRIES) ? State::Purge : State::Lockout, now_ms);
				}
			}
			break;

		case State::Firing:
			if (!wanted)
			{
				Enter(State::FanCooldown, now_ms);
			}
			break;

		case State::FanCooldown:
			if (elapsed >= FAN_COOLDOWN_MS)
			{
				Enter(State::Off, now_ms);
			}
			break;

		case State::Lockout:
			break;
		}
	}

	GasReading MockGasHeater::Reading() const
	{
		GasReading reading;
		reading.responding = (Fault::NoData != m_Fault);
		reading.firing = reading.responding && (State::Firing == m_State);
		reading.locked_out = reading.responding && (State::Lockout == m_State);
		reading.high_limit = reading.locked_out && (Fault::HighLimit == m_Fault);
		return reading;
	}

	float MockGasHeater::WaterOut() const
	{
		return m_WaterIn + (HeatW() / WATER_W_PER_DEGREE);
	}

}
// namespace HeaterBridge
