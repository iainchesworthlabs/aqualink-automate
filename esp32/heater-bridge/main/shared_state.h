#pragma once

#include <atomic>
#include <cstdint>

#include "freertos/FreeRTOS.h"

#include "bridge_app.h"
#include "bus_log.h"
#include "safety_guard.h"

namespace HeaterBridge
{

	uint64_t NowUs();
	uint64_t NowMs();

	// The same time as NowMs. Milliseconds always begin at 0 when the firmware starts, and the waiting times after a start depend on that.
	uint64_t ToMs(uint64_t time_us);

	// What the heating rules ask of the safety guard.
	struct ContactWishes
	{
		uint64_t at_ms{ 0 };
		bool heat_pump{ false };
		bool gas{ false };
		bool gas_permitted{ false };
		bool is_real_panel{ false };	// Otherwise it is a demonstration, and the relays stay open.
	};

	struct GuardState
	{
		GuardOutputs outputs{};
		bool heat_pump_is_closed{ false };
	};

	// What the tasks share. Each access is a copy of some bytes that takes a few microseconds, so the
	// reply loop and the guard never wait for a slow part of the program.
	class SharedState
	{
	public:
		static SharedState& Instance();

		// One atomic word, for the reply loop.
		void PublishReport(const HeaterReport& report, bool may_answer, PanelSource source);
		HeaterReport Report() const;
		bool MayAnswer() const;
		PanelSource Source() const;

		template<typename CHANGE>
		void ChangeLink(CHANGE&& change)
		{
			portENTER_CRITICAL(&m_Lock);
			change(m_Link);
			portEXIT_CRITICAL(&m_Lock);
		}
		LinkSnapshot Link();

		void Wish(const ContactWishes& wishes);
		ContactWishes Wishes();
		void PublishGuard(const GuardState& state);
		GuardState Guard();

		BusLog Messages{};
		std::atomic<bool> LinkResetWanted{ false };
		std::atomic<uint32_t> LinkResets{ 0 };		// For the bench panel, which has counters of its own.
		std::atomic<bool> SafetyResetWanted{ false };
		std::atomic<bool> StressIsOn{ false };
		std::atomic<uint32_t> KeeperSeconds{ 0 };	// Counts on while the other core works.

	private:
		std::atomic<uint32_t> m_Report{ 0 };
		portMUX_TYPE m_Lock = portMUX_INITIALIZER_UNLOCKED;
		LinkSnapshot m_Link{};
		ContactWishes m_Wishes{};
		GuardState m_Guard{};
	};

}
// namespace HeaterBridge
