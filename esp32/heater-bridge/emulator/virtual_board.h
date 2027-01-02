#pragma once

#include <functional>
#include <span>
#include <string>
#include <string_view>

#include "bridge_app.h"
#include "bus_listener.h"
#include "bus_log.h"
#include "safety_guard.h"

namespace HeaterBridge
{

	// The firmware without its board: the same rules, guard, protocol and mock heaters, for a PC.
	// Not safe for threads: the caller must lock it.
	class VirtualBoard
	{
	public:
		// mode is what the web page shows as the kind of board.
		VirtualBoard(PanelSource source, std::string mode, std::string address);

		// Returns false when the reply could not be sent in time.
		using Send = std::function<bool(std::span<const uint8_t>)>;

		// One byte from the panel, over a serial port or a cable. It sends the reply at once.
		void OnPanelByte(uint8_t byte, uint64_t now_ms, const Send& send);

		// Asks as the small panel, runs the rules and checks the safety. Call it about each 10 ms.
		void Update(uint64_t now_ms);

		const char* Command(std::string_view text);
		BridgeApp& App() { return m_App; }

		// Both return the text, which stays valid until the next call.
		std::string_view State(uint64_t now_ms);
		std::string_view History();
		std::string_view Settings();
		std::string_view Messages(uint32_t after, uint64_t now_ms);

	private:
		void AskAsBenchPanel(uint64_t now_ms);

		std::string m_Mode;
		std::string m_Address;
		BridgeApp m_App;
		BusLog m_Log{};
		BusListener m_Listener{ &m_Log };
		SafetyGuard m_Guard{};
		LinkSnapshot m_Link{};
		PanelSource m_Source;
		uint64_t m_LastPollMs{ 0 };
		uint64_t m_LastRulesMs{ 0 };
		std::array<char, 8'192> m_Buffer{};
	};

}
// namespace HeaterBridge
