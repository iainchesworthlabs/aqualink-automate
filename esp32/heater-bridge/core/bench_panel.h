#pragma once

#include <cstdint>
#include <array>

#include "jandy_frame.h"

namespace HeaterBridge
{

	// A small stand-in for the AquaLink panel, for demonstrations without the emulator. It has the
	// behaviour that matters here: a thermostat, a pump, and a cooldown after heating.
	class BenchPanel
	{
	public:
		static constexpr uint64_t COOLDOWN_MS{ 5 * 60'000 };
		static constexpr float REHEAT_BELOW{ 0.5F };

		void SpaMode(bool is_on, uint64_t now_ms);
		void SpaHeat(bool is_on) { m_SpaHeat = is_on; }
		void PoolHeat(bool is_on) { m_PoolHeat = is_on; }
		void SpaSetPoint(int degrees) { m_SpaSetPoint = degrees; }
		void Water(float degrees) { m_SpaWater = degrees; }

		// The heat of both heaters goes into the spa, or into the pool, which hardly changes.
		void Update(float heat_w, int spa_litres, uint64_t now_ms);
		void OnReply(const JandyFrame& frame, uint64_t now_ms);
		std::array<uint8_t, 5> Request() const;

		bool IsSpaMode() const { return m_SpaMode; }
		bool IsSpaHeat() const { return m_SpaHeat; }
		bool IsPoolHeat() const { return m_PoolHeat; }
		int SpaSetPoint() const { return m_SpaSetPoint; }
		bool IsCoolingDown() const { return m_CoolingDown; }
		bool SeesHeating() const { return m_SeesHeating; }
		bool SeesOffLine() const { return m_SeesOffLine; }
		uint8_t SeesFaults() const { return m_SeesFaults; }
		bool WaterFlows() const { return true; }
		float ActiveWater() const { return SpaValves() ? m_SpaWater : m_PoolWater; }

	private:
		bool SpaValves() const { return m_SpaMode || m_CoolingDown; }

		bool m_SpaMode{ false };
		bool m_SpaHeat{ false };
		bool m_PoolHeat{ false };
		int m_SpaSetPoint{ 38 };
		int m_PoolSetPoint{ 30 };
		float m_SpaWater{ 27.0F };
		float m_PoolWater{ 27.0F };
		bool m_HeatWanted{ false };
		bool m_CoolingDown{ false };
		uint64_t m_CooldownSinceMs{ 0 };
		uint64_t m_LastMs{ 0 };
		bool m_SeesHeating{ false };
		bool m_SeesOffLine{ false };
		uint8_t m_SeesFaults{ 0 };
	};

}
// namespace HeaterBridge
