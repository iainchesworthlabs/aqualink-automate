#pragma once

#include <array>
#include <atomic>
#include <cstdint>

namespace HeaterBridge
{

	// Passes the newest value from one writer to one reader. Neither ever waits for the other.
	template<typename VALUE>
	class TripleBuffer
	{
	public:
		explicit TripleBuffer(const VALUE& first) : m_Values{ first, first, first } {}

		void Write(const VALUE& value)
		{
			m_Values[m_Back] = value;
			m_Back = m_Middle.exchange(m_Back | IS_NEW, std::memory_order_acq_rel) & INDEX;
		}

		const VALUE& Read()
		{
			if (0 != (m_Middle.load(std::memory_order_relaxed) & IS_NEW))
			{
				m_Front = m_Middle.exchange(m_Front, std::memory_order_acq_rel) & INDEX;
			}
			return m_Values[m_Front];
		}

	private:
		static constexpr uint32_t INDEX{ 0x3 };
		static constexpr uint32_t IS_NEW{ 0x4 };

		std::array<VALUE, 3> m_Values;
		uint32_t m_Back{ 0 };				// Only the writer uses it.
		std::atomic<uint32_t> m_Middle{ 1 };
		uint32_t m_Front{ 2 };				// Only the reader uses it.
	};

}
// namespace HeaterBridge
