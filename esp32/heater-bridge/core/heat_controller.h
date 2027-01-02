#pragma once

#include <cstdint>

#include "jxi_device.h"

namespace HeaterBridge
{

	// Which heater warms the spa. The pool always uses the heat pump.
	enum class SpaHeater : uint8_t
	{
		Automatic,		// The heat pump, with gas when one of the rules asks for it.
		HeatPumpOnly,
		GasOnly,
	};

	// A choice for the present spa session only. It ends when the panel stops asking for spa heat.
	enum class SessionChoice : uint8_t
	{
		None,
		HeatFaster,
		NoGas,
	};

	// What the user can set. Zero switches a rule off.
	struct BoostSettings
	{
		SpaHeater spa_heater{ SpaHeater::Automatic };
		bool use_other_heater_on_fault{ true };
		int gas_from_set_point{ 39 };		// Gas always helps at this spa set point or above (degrees C).
		int gas_when_colder_by{ 8 };		// Gas helps when the spa is this much below its set point.
		int longest_boost_minutes{ 120 };
		int heat_pump_limit{ 30 };			// Above this water temperature gas heats alone (degrees C).
		int longest_warm_up_minutes{ 0 };	// Gas helps when the heat pump alone would need longer than this.

		bool IsValid() const;
	};

	struct HeatPumpReading
	{
		bool responding{ false };
		bool running{ false };
		bool water_sensor_open{ false };
		bool refrigerant_fault{ false };
		bool at_set_point{ false };			// It stopped because its own set point is reached.
	};

	struct GasReading
	{
		bool responding{ false };
		bool firing{ false };
		bool locked_out{ false };
		bool high_limit{ false };
		bool water_sensor_open{ false };
	};

	struct ControllerInputs
	{
		uint64_t now_ms{ 0 };
		bool panel_alive{ false };
		PanelRequest request{};
		HeatPumpReading heat_pump{};
		GasReading gas{};
		bool safety_stop{ false };			// The guard opened the contacts, so everything starts again from off.
	};

	namespace Alert
	{
		inline constexpr uint8_t HEAT_PUMP_NOT_RUNNING{ 0x01 };
		inline constexpr uint8_t GAS_LOCKED_OUT{ 0x02 };
		inline constexpr uint8_t GAS_SILENT{ 0x04 };
		inline constexpr uint8_t BOOST_TOO_LONG{ 0x08 };
		inline constexpr uint8_t HEAT_PUMP_FAULT{ 0x10 };
		inline constexpr uint8_t TAKEOVER{ 0x20 };		// One heater works in place of the other.
		inline constexpr uint8_t NO_HEAT{ 0x40 };		// Heat is wanted, and no heater can give it.
		inline constexpr uint8_t HEAT_PUMP_LIMIT{ 0x80 };	// Not a fault: the water is too warm for the heat pump.
	}

	enum class GasReason : uint8_t
	{
		NotNeeded,
		SetPoint,
		ColdSpa,
		SlowHeatPump,
		HeatFaster,
		GasChosen,
		HeatPumpFailed,
		HeatPumpLimit,
	};

	struct ControllerOutputs
	{
		bool heat_pump_contact{ false };
		bool gas_demand{ false };
		bool gas_cut_off_closed{ false };	// Closed = gas is permitted. Open is the safe state.
		int gas_set_point{ 0 };
		GasReason gas_reason{ GasReason::NotNeeded };
		uint32_t restart_wait_s{ 0 };		// Time until a heater may start again.
		uint8_t alerts{ 0 };
		HeaterReport report{};
	};

	// Decides which heaters run. It has no clock and no input or output of its own, so the same code
	// runs on the board and in the tests on a PC.
	class HeatController
	{
	public:
		static constexpr int HIGHEST_GAS_SET_POINT{ 400 };			// 40 degrees C: the limit in the HX70 manual.
		static constexpr uint64_t RESTART_WAIT_MS{ 5 * 60'000 };
		static constexpr uint64_t WATER_SETTLE_MS{ 3 * 60'000 };
		static constexpr uint64_t WATER_UNKNOWN_MS{ 10'000 };
		static constexpr uint64_t GAS_SILENT_MS{ 90'000 };
		static constexpr int HEAT_PUMP_BACK_BELOW{ 10 };			// One degree: the smallest step that the panel sends.
		static constexpr uint64_t HEAT_PUMP_PROVED_MS{ 5 * 60'000 };
		static constexpr uint64_t HEAT_PUMP_START_LIMIT_MS{ 5 * 60'000 };

		explicit HeatController(uint64_t now_ms);

		const ControllerOutputs& Update(const ControllerInputs& inputs);
		const ControllerOutputs& Outputs() const { return m_Outputs; }

		void Settings(const BoostSettings& settings) { m_Settings = settings; }
		const BoostSettings& Settings() const { return m_Settings; }

		void Choose(SessionChoice choice) { m_Choice = choice; }
		SessionChoice Choice() const { return m_Choice; }

		// Permits gas again after a lockout or a silent heater. Only a person may do this.
		void ResetGas() { m_GasBlockedBy = 0; }

	private:
		class Stage
		{
		public:
			explicit Stage(uint64_t now_ms) : m_ChangedMs(now_ms) {}

			void Request(bool wanted, uint64_t now_ms);
			bool IsOn() const { return m_IsOn; }
			uint64_t InStateFor(uint64_t now_ms) const { return now_ms - m_ChangedMs; }
			uint64_t WaitMs(uint64_t now_ms) const;

		private:
			bool m_IsOn{ false };
			uint64_t m_ChangedMs;	// A restart of the board counts as a stop of the heater.
		};

		GasReason DecideGas(const ControllerInputs& inputs, bool spa_heat);
		void CheckGasHealth(const ControllerInputs& inputs);
		void CheckHeatPumpHealth(const ControllerInputs& inputs, bool heat);
		void CheckHeatPumpPace(const ControllerInputs& inputs, bool spa_heat);

		BoostSettings m_Settings{};
		Stage m_HeatPump;
		Stage m_Gas;
		bool m_WaterIsKnown{ false };
		uint64_t m_WaterKnownMs{ 0 };
		bool m_SpaIsActive{ false };
		uint64_t m_SpaActiveSinceMs{ 0 };
		SessionChoice m_Choice{ SessionChoice::None };
		bool m_ColdBoost{ false };
		bool m_HeatPumpTooSlow{ false };
		bool m_PaceHasStep{ false };		// The water has risen once, so the next rise is a full degree.
		int m_PaceWater{ 0 };
		uint64_t m_PaceSinceMs{ 0 };
		uint64_t m_PaceStepMs{ 0 };			// Time for the last full degree.
		bool m_HeatPumpFailed{ false };
		bool m_HeatPumpAtLimit{ false };
		uint64_t m_HeatPumpRanMs{ 0 };			// The last time that it ran.
		uint64_t m_HeatPumpNotRunningMs{ 0 };	// The last time that it did not run well.
		bool m_BoostTooLong{ false };
		uint64_t m_GasHeardMs;
		uint8_t m_GasBlockedBy{ 0 };
		ControllerOutputs m_Outputs{};
	};

}
// namespace HeaterBridge
