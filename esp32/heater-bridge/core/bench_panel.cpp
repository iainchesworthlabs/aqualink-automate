#include "bench_panel.h"

#include <cmath>

namespace HeaterBridge
{

	void BenchPanel::SpaMode(bool is_on, uint64_t now_ms)
	{
		if (m_SpaMode && !is_on && m_SeesHeating)
		{
			m_CoolingDown = true;
			m_CooldownSinceMs = now_ms;
		}
		else if (is_on)
		{
			m_CoolingDown = false;
		}
		m_SpaMode = is_on;
	}

	void BenchPanel::Update(float heat_w, int spa_litres, uint64_t now_ms)
	{
		const float seconds = static_cast<float>(now_ms - m_LastMs) / 1000.0F;
		m_LastMs = now_ms;

		if (SpaValves() && (0 < spa_litres))
		{
			m_SpaWater += (heat_w * seconds) / (static_cast<float>(spa_litres) * 4'186.0F);
		}

		if (m_CoolingDown && ((now_ms - m_CooldownSinceMs) >= COOLDOWN_MS))
		{
			m_CoolingDown = false;
		}

		const bool is_enabled = m_SpaMode ? m_SpaHeat : (m_PoolHeat && !m_CoolingDown);
		const auto set_point = static_cast<float>(m_SpaMode ? m_SpaSetPoint : m_PoolSetPoint);
		const float water = ActiveWater();
		if (!is_enabled || (water >= set_point))
		{
			m_HeatWanted = false;
		}
		else if (water < (set_point - REHEAT_BELOW))
		{
			m_HeatWanted = true;
		}
	}

	void BenchPanel::OnReply(const JandyFrame& frame, uint64_t)
	{
		if ((0x00 == frame.destination) && (0x0D == frame.command) && (3 <= frame.data_size))
		{
			m_SeesHeating = (0 != (frame.data[0] & 0x08));
			m_SeesOffLine = (0 != (frame.data[0] & 0x10));
			m_SeesFaults = frame.data[2];
		}
	}

	std::array<uint8_t, 5> BenchPanel::Request() const
	{
		uint8_t flags = 0x04 | 0x10;
		flags |= SpaValves() ? 0x02 : 0x01;
		flags |= m_HeatWanted ? 0x08 : 0x00;

		return
		{
			0x0C,
			flags,
			static_cast<uint8_t>(m_PoolSetPoint),
			static_cast<uint8_t>(m_SpaSetPoint),
			static_cast<uint8_t>(std::floor(ActiveWater())),
		};
	}

}
// namespace HeaterBridge
