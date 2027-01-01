#pragma once

#include <algorithm>
#include <array>
#include <cstdint>

namespace HeaterBridge
{

	// Counts durations in fixed steps. One writer; a reader may see a count that is one behind.
	class LatencyStats
	{
	public:
		static constexpr std::array<uint32_t, 10> LIMITS_US{ 100, 250, 500, 750, 1'000, 1'500, 2'000, 5'000, 10'000, UINT32_MAX };

		void Add(uint32_t duration_us)
		{
			const auto limit = std::find_if(LIMITS_US.begin(), LIMITS_US.end(), [=](uint32_t value) { return duration_us <= value; });
			++m_Counts[static_cast<std::size_t>(limit - LIMITS_US.begin())];
			++m_Total;
			m_SumUs += duration_us;
			m_LastUs = duration_us;
			m_LongestUs = std::max(m_LongestUs, duration_us);
			m_ShortestUs = std::min(m_ShortestUs, duration_us);
		}

		uint32_t Total() const { return m_Total; }
		uint32_t LastUs() const { return m_LastUs; }
		uint32_t LongestUs() const { return m_LongestUs; }
		uint32_t ShortestUs() const { return (0 == m_Total) ? 0 : m_ShortestUs; }
		uint32_t AverageUs() const { return (0 == m_Total) ? 0 : static_cast<uint32_t>(m_SumUs / m_Total); }
		const std::array<uint32_t, LIMITS_US.size()>& Counts() const { return m_Counts; }

	private:
		std::array<uint32_t, LIMITS_US.size()> m_Counts{};
		uint64_t m_SumUs{ 0 };
		uint32_t m_Total{ 0 };
		uint32_t m_LastUs{ 0 };
		uint32_t m_LongestUs{ 0 };
		uint32_t m_ShortestUs{ UINT32_MAX };
	};

}
// namespace HeaterBridge
