#pragma once

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <span>

#include "jandy_frame.h"

namespace HeaterBridge
{

	// The last messages on the link, for the console. Adding one never waits and takes no memory.
	// A reader skips a message that is overwritten at the same moment.
	class BusLog
	{
	public:
		static constexpr std::size_t CAPACITY{ 256 };
		static constexpr std::size_t MAX_BYTES{ 20 };		// A longer message is cut, and says so.

		void Add(const JandyFrame& frame, bool is_sent, uint64_t now_ms);

		// Writes the messages after the given number as JSON, the oldest first, as many as fit:
		// {"now":1300,"next":5,"frames":[[4,1200,0,"68 0c 1a 4e 64 50",0]]}, with number, time in ms, sent, bytes, cut.
		std::size_t Write(uint32_t after, uint64_t now_ms, std::span<char> buffer) const;

	private:
		struct Entry
		{
			std::atomic<uint32_t> number{ 0 };		// Zero: empty, or being written.
			uint32_t at_ms{ 0 };
			uint8_t size{ 0 };
			bool is_sent{ false };
			bool is_cut{ false };
			std::array<uint8_t, MAX_BYTES> bytes{};
		};

		std::array<Entry, CAPACITY> m_Entries{};
		std::atomic<uint32_t> m_Last{ 0 };
	};

}
// namespace HeaterBridge
