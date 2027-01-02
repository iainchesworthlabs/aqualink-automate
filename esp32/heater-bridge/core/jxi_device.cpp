#include "jxi_device.h"

namespace HeaterBridge
{

	namespace
	{
		constexpr uint8_t MASTER_ADDRESS{ 0x00 };

		constexpr uint8_t COMMAND_PROBE{ 0x00 };
		constexpr uint8_t COMMAND_ACK{ 0x01 };
		constexpr uint8_t COMMAND_HEATER_REQUEST{ 0x0C };
		constexpr uint8_t COMMAND_HEATER_STATUS{ 0x0D };

		constexpr uint8_t REQUEST_POOL_ACTIVE{ 0x01 };
		constexpr uint8_t REQUEST_SPA_ACTIVE{ 0x02 };
		constexpr uint8_t REQUEST_CELSIUS{ 0x04 };
		constexpr uint8_t REQUEST_HEAT_WANTED{ 0x08 };
		constexpr uint8_t REQUEST_WATER_VALID{ 0x10 };
		constexpr uint8_t WATER_UNKNOWN{ 0xFF };
		constexpr std::size_t REQUEST_SIZE{ 4 };

		constexpr uint8_t STATUS_HEATING{ 0x08 };
		constexpr uint8_t STATUS_OFF_LINE{ 0x10 };
	}

	int CelsiusTenths(uint8_t wire_value, bool is_celsius)
	{
		if (is_celsius)
		{
			return wire_value * 10;
		}

		const int scaled = (static_cast<int>(wire_value) - 32) * 50;
		return (scaled + ((scaled >= 0) ? 4 : -4)) / 9;
	}

	std::optional<WireBytes> JxiDevice::OnFrame(const JandyFrame& frame, const HeaterReport& report, uint64_t now_ms)
	{
		if (ADDRESS != frame.destination)
		{
			return std::nullopt;
		}

		if (COMMAND_PROBE == frame.command)
		{
			// A panel that comes back starts with a probe. What it wanted before the pause is void.
			if ((now_ms - m_LastRequestMs) >= PANEL_TIMEOUT_MS)
			{
				m_Request = {};
			}

			m_LastFrameMs = now_ms;
			++m_Requests;

			const std::array<uint8_t, 3> ack{ COMMAND_ACK, 0x00, 0x00 };
			return EncodeFrame(MASTER_ADDRESS, ack);
		}

		if ((COMMAND_HEATER_REQUEST != frame.command) || (frame.data_size < REQUEST_SIZE))
		{
			return std::nullopt;
		}

		m_LastFrameMs = now_ms;
		m_LastRequestMs = now_ms;
		++m_Requests;

		const uint8_t flags = frame.data[0];
		const bool is_celsius = (0 != (flags & REQUEST_CELSIUS));

		m_Request.pool_active = (0 != (flags & REQUEST_POOL_ACTIVE));
		m_Request.spa_active = (0 != (flags & REQUEST_SPA_ACTIVE));
		m_Request.heat_wanted = (0 != (flags & REQUEST_HEAT_WANTED));
		m_Request.water_valid = (0 != (flags & REQUEST_WATER_VALID)) && (WATER_UNKNOWN != frame.data[3]);
		m_Request.pool_set_point = CelsiusTenths(frame.data[1], is_celsius);
		m_Request.spa_set_point = CelsiusTenths(frame.data[2], is_celsius);
		m_Request.water = m_Request.water_valid ? CelsiusTenths(frame.data[3], is_celsius) : 0;

		uint8_t state = 0;
		state |= report.heating ? STATUS_HEATING : 0;
		state |= report.off_line ? STATUS_OFF_LINE : 0;

		const std::array<uint8_t, 4> status{ COMMAND_HEATER_STATUS, state, 0x00, report.faults };
		return EncodeFrame(MASTER_ADDRESS, status);
	}

	bool JxiDevice::PanelIsAlive(uint64_t now_ms) const
	{
		return (0 < m_Requests) && ((now_ms - m_LastFrameMs) < PANEL_TIMEOUT_MS);
	}

}
// namespace HeaterBridge
