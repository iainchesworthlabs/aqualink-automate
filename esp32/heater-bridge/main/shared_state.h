#pragma once

#include <atomic>
#include <cstdint>

#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"

#include "bridge_app.h"

namespace HeaterBridge
{

	uint64_t NowUs();
	uint64_t NowMs();

	// What the real-time loop and the rest of the program share. The loop never waits for the rest:
	// it reads one atomic word, and publishes its facts in a copy that takes a few microseconds.
	class SharedState
	{
	public:
		static SharedState& Instance();

		void PublishReport(const HeaterReport& report, bool may_answer, PanelSource source);
		HeaterReport Report() const;
		bool MayAnswer() const;
		PanelSource Source() const;

		template<typename CHANGE>
		void ChangeLink(CHANGE&& change)
		{
			portENTER_CRITICAL(&m_LinkLock);
			change(m_Link);
			portEXIT_CRITICAL(&m_LinkLock);
		}
		LinkSnapshot Link();

		std::atomic<bool> LinkResetWanted{ false };
		std::atomic<uint32_t> LinkResets{ 0 };		// For the bench panel, which has counters of its own.
		std::atomic<bool> StressIsOn{ false };

	private:
		std::atomic<uint32_t> m_Report{ 0 };
		portMUX_TYPE m_LinkLock = portMUX_INITIALIZER_UNLOCKED;
		LinkSnapshot m_Link{};
	};

	// The application with its lock. Only slow tasks use it.
	class LockedApp
	{
	public:
		static void Create(const StoredSettings& settings);

		LockedApp();
		~LockedApp();
		LockedApp(const LockedApp&) = delete;
		LockedApp& operator=(const LockedApp&) = delete;

		BridgeApp* operator->() const;
	};

	// Writes what the web page shows: the application, and facts about the board.
	std::size_t WriteFullState(std::span<char> buffer);

	// Commands for the board itself, and otherwise for the application.
	const char* RunCommand(std::string_view text);

}
// namespace HeaterBridge
