#pragma once

#include <cstdint>

#include "heat_controller.h"

namespace HeaterBridge
{

	// Stand-ins for the two heaters. The numbers are typical values, not measurements of the real
	// equipment, apart from the heat pump: its plate (10.7 kW), its manual (32 degrees) and its power meter.
	// All temperatures are in degrees Celsius.

	class MockHeatPump
	{
	public:
		enum class Fault : uint8_t
		{
			None,
			LowRefrigerant,
			WaterSensorOpen,
			DoesNotStart,
			NoData,
		};

		static constexpr float HEAT_OUTPUT_W{ 10'700.0F };
		static constexpr uint64_t START_DELAY_MS{ 100'000 };	// The fan runs alone first.

		// The contact is the only control. The rest is what the unit could tell over a data link.
		void Update(bool contact_closed, bool water_flows, float water_in, uint64_t now_ms);
		void InjectFault(Fault fault) { m_Fault = fault; }

		// The set point on the unit itself. It stops there, whatever the contact says.
		void OwnSetPoint(float degrees) { m_OwnSetPoint = degrees; }

		// Cold air takes heat output away. One is the output on the plate.
		void Output(float share) { m_Output = share; }

		HeatPumpReading Reading() const;
		bool IsRunning() const { return m_Running; }
		Fault ActiveFault() const { return m_Fault; }
		float PowerW() const { return m_Running ? 2'300.0F : (m_Waiting ? 136.0F : 3.0F); }
		float HeatW() const { return m_Running ? (HEAT_OUTPUT_W * m_Output) : 0.0F; }
		float WaterIn() const { return m_WaterIn; }
		float WaterOut() const;
		uint32_t Starts() const { return m_Starts; }
		uint32_t RunSeconds() const { return static_cast<uint32_t>(m_RunMs / 1000); }

	private:
		Fault m_Fault{ Fault::None };
		bool m_Waiting{ false };
		bool m_Running{ false };
		uint64_t m_WaitingSinceMs{ 0 };
		uint64_t m_LastMs{ 0 };
		uint64_t m_RunMs{ 0 };
		uint32_t m_Starts{ 0 };
		float m_WaterIn{ 0.0F };
		float m_OwnSetPoint{ 32.0F };
		float m_Output{ 1.0F };
	};

	class MockGasHeater
	{
	public:
		enum class State : uint8_t
		{
			Off,
			Purge,
			Ignition,
			Firing,
			FanCooldown,
			Lockout,
		};

		enum class Fault : uint8_t
		{
			None,
			NoIgnition,
			HighLimit,
			NoData,
		};

		static constexpr float HEAT_OUTPUT_W{ 15'000.0F };
		static constexpr uint64_t PURGE_MS{ 15'000 };
		static constexpr uint64_t IGNITION_MS{ 5'000 };
		static constexpr uint64_t FAN_COOLDOWN_MS{ 60'000 };
		static constexpr int IGNITION_TRIES{ 3 };

		// The heater keeps its own protection: no flame without water flow or with the cut-off open.
		void Update(bool demand, int set_point_tenths, bool cut_off_closed, bool water_flows, float water_in, uint64_t now_ms);
		void InjectFault(Fault fault);

		GasReading Reading() const;
		State CurrentState() const { return m_State; }
		Fault ActiveFault() const { return m_Fault; }
		float HeatW() const { return (State::Firing == m_State) ? HEAT_OUTPUT_W : 0.0F; }
		float WaterIn() const { return m_WaterIn; }
		float WaterOut() const;
		uint32_t Ignitions() const { return m_Ignitions; }

	private:
		void Enter(State state, uint64_t now_ms);

		State m_State{ State::Off };
		Fault m_Fault{ Fault::None };
		uint64_t m_SinceMs{ 0 };
		int m_Tries{ 0 };
		uint32_t m_Ignitions{ 0 };
		float m_WaterIn{ 0.0F };
	};

}
// namespace HeaterBridge
