#include "bus_log.h"

#include <algorithm>
#include <cstdio>

namespace HeaterBridge
{

	void BusLog::Add(const JandyFrame& frame, bool is_sent, uint64_t now_ms)
	{
		const auto number = m_Last.load(std::memory_order_relaxed) + 1;
		auto& entry = m_Entries[number % CAPACITY];

		entry.number.store(0, std::memory_order_release);
		std::atomic_thread_fence(std::memory_order_release);
		entry.at_ms = static_cast<uint32_t>(now_ms);
		entry.is_sent = is_sent;
		entry.bytes[0] = frame.destination;
		entry.bytes[1] = frame.command;
		const auto data_size = std::min(frame.data_size, MAX_BYTES - 2);
		std::copy_n(frame.data.begin(), data_size, entry.bytes.begin() + 2);
		entry.size = static_cast<uint8_t>(data_size + 2);
		entry.is_cut = (data_size < frame.data_size);
		entry.number.store(number, std::memory_order_release);
		m_Last.store(number, std::memory_order_release);
	}

	std::size_t BusLog::Write(uint32_t after, uint64_t now_ms, std::span<char> buffer) const
	{
		constexpr std::size_t LONGEST_ENTRY{ 40 + 3 * MAX_BYTES };
		const auto last = m_Last.load(std::memory_order_acquire);

		// A number from before a restart of the board starts again at the oldest message.
		const auto oldest = (last > (CAPACITY - 1)) ? (last - (CAPACITY - 1)) : 0;
		auto number = ((after > last) || (after < oldest)) ? oldest : after;

		if (buffer.size() < (2 * LONGEST_ENTRY))
		{
			return 0;
		}

		// The number of the last message comes at the end, when it is known how many fitted.
		std::size_t size = static_cast<std::size_t>(std::snprintf(buffer.data(), buffer.size(), "{\"now\":%lu,\"frames\":[", static_cast<unsigned long>(now_ms)));
		const char* separator = "";
		while ((number < last) && ((buffer.size() - size) >= (2 * LONGEST_ENTRY)))
		{
			++number;
			const auto& entry = m_Entries[number % CAPACITY];
			if (number != entry.number.load(std::memory_order_acquire))
			{
				continue;
			}
			const auto at_ms = entry.at_ms;
			const auto is_sent = entry.is_sent;
			const auto is_cut = entry.is_cut;
			const auto byte_count = std::min<std::size_t>(entry.size, MAX_BYTES);
			const auto bytes = entry.bytes;
			std::atomic_thread_fence(std::memory_order_acquire);
			if (number != entry.number.load(std::memory_order_relaxed))
			{
				continue;
			}

			size += static_cast<std::size_t>(std::snprintf(buffer.data() + size, buffer.size() - size, "%s[%lu,%lu,%d,\"",
				separator, static_cast<unsigned long>(number), static_cast<unsigned long>(at_ms), is_sent ? 1 : 0));
			for (std::size_t i = 0; i < byte_count; ++i)
			{
				size += static_cast<std::size_t>(std::snprintf(buffer.data() + size, buffer.size() - size, (0 == i) ? "%02x" : " %02x", bytes[i]));
			}
			size += static_cast<std::size_t>(std::snprintf(buffer.data() + size, buffer.size() - size, "\",%d]", is_cut ? 1 : 0));
			separator = ",";
		}
		size += static_cast<std::size_t>(std::snprintf(buffer.data() + size, buffer.size() - size, "],\"next\":%lu}", static_cast<unsigned long>(number)));
		return size;
	}

}
// namespace HeaterBridge
