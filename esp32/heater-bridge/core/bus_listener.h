#pragma once

#include <cstdint>
#include <optional>

#include "jandy_frame.h"
#include "jxi_device.h"

namespace HeaterBridge
{

	// What the installer must know about the link before the board may answer on it.
	struct LinkHealth
	{
		uint32_t good_frames{ 0 };
		uint32_t damaged_frames{ 0 };
		uint32_t heater_polls{ 0 };		// Messages to the address of the JXi.
		uint32_t other_answers{ 0 };	// A real JXi is there already: two would talk at once.
	};

	// Watches the link, and answers as a JXi only when it is told to.
	class BusListener
	{
	public:
		// The reply to send, if any. The caller must send it at once or not at all.
		std::optional<WireBytes> OnByte(uint8_t byte, const HeaterReport& report, bool may_answer, uint64_t now_ms);

		const JxiDevice& Device() const { return m_Device; }
		LinkHealth Health() const;
		void ResetHealth();

	private:
		JandyFrameDecoder m_Decoder{};
		JxiDevice m_Device{};
		LinkHealth m_Health{};
		uint32_t m_DamagedBefore{ 0 };
		bool m_PollIsOpen{ false };
	};

}
// namespace HeaterBridge
