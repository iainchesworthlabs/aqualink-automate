#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string_view>

#include "bench_panel.h"
#include "bus_listener.h"
#include "heat_controller.h"
#include "latency_stats.h"
#include "mock_heaters.h"
#include "safety_guard.h"

namespace HeaterBridge
{

	// Where the panel messages come from.
	enum class PanelSource : uint8_t
	{
		AquaLink,		// The cable of the panel. The only source for which the real contacts may close.
		BenchPanel,		// The small panel on this board, over two UARTs at 9600 baud.
		UsbBridge,		// The AquaLink emulator, through the bench tool on the PC.
	};

	struct StoredSettings
	{
		static constexpr uint32_t CURRENT_VERSION{ 3 };

		uint32_t version{ CURRENT_VERSION };
		BoostSettings boost{};
		int spa_litres{ 0 };			// Zero: not known, so no time estimate.
		bool may_answer{ false };		// Off until the installation check is complete.
		bool profiling{ true };
		std::array<char, 25> name{ "Heater bridge" };
	};

	// Facts from the real-time loop, copied for the slower parts of the program.
	struct LinkSnapshot
	{
		PanelSource source{ PanelSource::AquaLink };
		bool panel_alive{ false };
		bool has_answered{ false };
		uint64_t last_answer_ms{ 0 };	// Of the last reply that was really sent.
		PanelRequest request{};
		LinkHealth health{};
		LatencyStats reply{};			// Measured by the JXi: last byte received to first byte sent.
		LatencyStats wire{};			// Measured by the bench panel: the gap that a panel sees.
		uint32_t replies_sent{ 0 };
		uint32_t replies_dropped{ 0 };
		uint32_t bench_no_reply{ 0 };
	};

	struct HistoryPoint
	{
		int16_t water{ 0 };				// Tenths of a degree C.
		uint8_t flags{ 0 };				// 1: heat pump runs, 2: gas burns, 4: valid.
	};

	struct Event
	{
		uint64_t at_ms{ 0 };
		const char* code{ "" };
	};

	// Everything except the real-time reply: settings, rules, mock heaters, and the texts for the
	// web page. It knows nothing of the board, so the tests run it on a PC.
	class BridgeApp
	{
	public:
		static constexpr uint64_t HISTORY_STEP_MS{ 30'000 };

		explicit BridgeApp(const StoredSettings& settings, PanelSource source = PanelSource::AquaLink);

		// real_ms is the clock of the board. The heaters can run on a faster clock in a demonstration.
		void Update(uint64_t real_ms, const LinkSnapshot& link, SafetyStop safety_stop = SafetyStop::None);

		// Returns "ok", or the reason why the command was refused.
		const char* Command(std::string_view text);

		// Writes JSON and returns its size. Zero: the buffer is too small.
		std::size_t WriteState(std::span<char> buffer) const;
		std::size_t WriteHistory(std::span<char> buffer) const;

		// The settings as commands, one on each line. To restore them, send the lines.
		std::size_t WriteSettings(std::span<char> buffer) const;

		const StoredSettings& Settings() const { return m_Settings; }
		bool TakeSettingsChanged();
		bool TakeLinkReset();
		bool TakeSafetyReset();
		const ControllerOutputs& Outputs() const { return m_Controller.Outputs(); }
		BenchPanel& Bench() { return m_Bench; }
		const BenchPanel& Bench() const { return m_Bench; }
		PanelSource Source() const { return m_Source; }

		// A demonstration starts to answer by itself. That never counts for the cable of the panel.
		bool MayAnswer() const { return (PanelSource::AquaLink == m_Source) ? m_Settings.may_answer : m_DemoMayAnswer; }
		bool IsHeating() const { return Outputs().heat_pump_contact || Outputs().gas_demand; }
		bool BenchCableIsConnected() const { return m_BenchCable; }
		uint64_t AppMs() const { return m_AppMs; }

		// The state of the contact after the safety guard. Without it the contact follows the rules.
		void HeatPumpContact(std::optional<bool> is_closed) { m_RealContact = is_closed; }

	private:
		void Record(const char* code);
		void RecordChanges();
		int MinutesToReady() const;

		StoredSettings m_Settings;
		HeatController m_Controller;
		MockHeatPump m_HeatPump{};
		MockGasHeater m_Gas{};
		BenchPanel m_Bench{};
		PanelSource m_Source;
		bool m_DemoMayAnswer{ false };
		SafetyStop m_SafetyStop{ SafetyStop::None };
		LinkSnapshot m_Link{};

		uint64_t m_RealMs{ 0 };
		uint32_t m_StopAfterMs{ 0 };	// From the last reply to the panel to both heaters off.
		uint64_t m_AppMs{ 0 };
		uint32_t m_Speed{ 1 };
		bool m_Contact{ false };
		std::optional<bool> m_RealContact{};
		bool m_SettingsChanged{ false };
		bool m_LinkReset{ false };
		bool m_SafetyReset{ false };
		bool m_BenchCable{ true };
		bool m_WaterFlows{ false };

		std::array<Event, 24> m_Events{};
		std::size_t m_EventCount{ 0 };
		uint8_t m_LastAlerts{ 0 };
		bool m_LastContact{ false };
		bool m_LastGas{ false };
		bool m_LastAlive{ false };
		bool m_LastServed{ false };	// The requests of the panel count.

		std::array<HistoryPoint, 240> m_History{};
		std::size_t m_HistoryCount{ 0 };
		uint64_t m_LastHistoryMs{ 0 };
	};

}
// namespace HeaterBridge
