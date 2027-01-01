#pragma once

#include <cstdint>
#include <optional>

#include "jandy_frame.h"

namespace HeaterBridge
{

	// What the panel asked for in its last heater request (command 0x0C).
	struct PanelRequest
	{
		bool pool_active{ false };
		bool spa_active{ false };
		bool heat_wanted{ false };
		bool water_valid{ false };
		int pool_set_point{ 0 };	// All temperatures are in tenths of a degree Celsius.
		int spa_set_point{ 0 };
		int water{ 0 };
	};

	// Fault flags of a JXi answer, with the meaning that Jandy's LXi emulator gives them.
	namespace JxiFault
	{
		inline constexpr uint8_t WATER_SENSOR_SHORTED{ 0x01 };
		inline constexpr uint8_t WATER_SENSOR_OPEN{ 0x02 };
		inline constexpr uint8_t HIGH_WATER_TEMPERATURE{ 0x04 };
		inline constexpr uint8_t FIELD_INTERLOCK{ 0x08 };
		inline constexpr uint8_t HIGH_LIMIT{ 0x10 };
		inline constexpr uint8_t AIR_SENSOR_SHORTED{ 0x20 };
	}

	// What the one JXi tells the panel about all heaters behind it.
	struct HeaterReport
	{
		bool heating{ false };
		bool off_line{ false };
		uint8_t faults{ 0 };
	};

	int CelsiusTenths(uint8_t wire_value, bool is_celsius);

	// Answers as one Jandy JXi. It only reads the frame and builds the reply: no waits, no memory
	// allocation, no locks. The caller sends the reply, or drops it when it is too late.
	class JxiDevice
	{
	public:
		static constexpr uint8_t ADDRESS{ 0x68 };
		static constexpr uint64_t PANEL_TIMEOUT_MS{ 10'000 };

		// The reply, or nothing when the frame is not for this device.
		std::optional<WireBytes> OnFrame(const JandyFrame& frame, const HeaterReport& report, uint64_t now_ms);

		// Everything that the panel last asked for is void when the panel is silent.
		bool PanelIsAlive(uint64_t now_ms) const;

		uint64_t LastFrameMs() const { return m_LastFrameMs; }
		const PanelRequest& Request() const { return m_Request; }
		uint32_t Requests() const { return m_Requests; }

	private:
		PanelRequest m_Request{};
		uint64_t m_LastFrameMs{ 0 };
		uint32_t m_Requests{ 0 };
	};

}
// namespace HeaterBridge
