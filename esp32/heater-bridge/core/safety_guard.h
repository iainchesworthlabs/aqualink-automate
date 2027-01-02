#pragma once

#include <cstdint>

namespace HeaterBridge
{

	// Why the guard opened both contacts.
	enum class SafetyStop : uint8_t
	{
		None,
		ControlStalled,		// The heating rules did not run in time.
		PanelSilent,		// No request of the panel was answered for too long.
		WaterUnknown,		// A heater is on, and the water temperature is missing or impossible.
		WaterTooHot,
		HeatPumpTooHot,		// The water is above the range of the heat pump.
		ContactStuck,		// A contact stays closed after it was told to open.
		Restarts,			// The board restarted by itself again and again.
	};

	const char* Name(SafetyStop stop);

	struct GuardInputs
	{
		uint64_t now_ms{ 0 };
		uint64_t control_ran_ms{ 0 };		// When the heating rules last finished.
		bool has_answered{ false };
		uint64_t last_answer_ms{ 0 };		// The last reply that was really sent to the panel.
		bool water_valid{ false };
		int water{ 0 };						// Tenths of a degree C.
		bool heat_pump_wanted{ false };
		bool gas_wanted{ false };
		bool gas_permitted{ false };
		bool heat_pump_is_closed{ false };	// Read back from the contacts.
		bool gas_is_closed{ false };
	};

	struct GuardOutputs
	{
		bool heat_pump_contact{ false };
		bool gas_contact{ false };
		bool watchdog_pulse{ false };		// Changes at each check, and stands still after a stop.
		SafetyStop stop{ SafetyStop::None };
	};

	// The last word on both contacts. It knows nothing of the heating rules and repeats the limits that
	// matter for safety, so that a mistake in the rules cannot keep a heater on.
	class SafetyGuard
	{
	public:
		static constexpr uint64_t CHECK_INTERVAL_MS{ 10 };
		static constexpr uint64_t CONTROL_LIMIT_MS{ 500 };
		static constexpr uint64_t PANEL_LIMIT_MS{ 12'000 };			// The rules stop after 10 seconds.
		static constexpr uint64_t WATER_UNKNOWN_LIMIT_MS{ 15'000 };
		static constexpr uint64_t CONTACT_LIMIT_MS{ 500 };
		static constexpr int LOWEST_WATER{ 10 };
		static constexpr int HIGHEST_WATER{ 410 };
		static constexpr int HIGHEST_HEAT_PUMP_WATER{ 330 };
		static constexpr int RESTARTS_ALLOWED{ 3 };

		explicit SafetyGuard(int faulty_restarts = 0);

		const GuardOutputs& Check(const GuardInputs& inputs);
		const GuardOutputs& Outputs() const { return m_Outputs; }

		// Ends a stop that waits for a person: a contact that stuck, or repeated restarts.
		void Reset();

	private:
		SafetyStop FindReason(const GuardInputs& inputs);

		GuardOutputs m_Outputs{};
		uint64_t m_WaterKnownMs{ 0 };
		uint64_t m_ContactsGoodMs{ 0 };
	};

}
// namespace HeaterBridge
