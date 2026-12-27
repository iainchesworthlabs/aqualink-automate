#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <unordered_map>
#include <unordered_set>

#include "devices/jandy_device_types.h"
#include "messages/jandy_message_ids.h"

namespace AqualinkAutomate::Equipment
{

	// Finds an AqualinkTouch address with no panel, for the one more emulated panel that makes page
	// commands faster beside a real iAqualink (--jandy-fast-touch-panel).
	//
	// The controller probes each address that can have a panel. An address is free if there was never
	// an answer from it, and the controller probed it several times after its last other message.
	//
	// After a quick restart, the controller still sends messages to the panel that the app emulated
	// before. They get no answer, so the controller stops and probes the address again.
	class FastTouchAddress
	{
	public:
		static constexpr std::uint8_t PROBES_WITH_NO_ANSWER{ 3 };

		// Not 0x33: a real iAqualink uses it. In order of preference.
		static constexpr std::array<std::uint8_t, 3> CANDIDATES{ 0x30, 0x31, 0x32 };

		// Give each message on the bus.
		void OnMessage(const Devices::JandyDeviceType& destination, Messages::JandyMessageIds id);

		bool IsFree(std::uint8_t address) const;

		// True for a candidate, or its 0xA0 half, from which there was no answer until now.
		bool IsSilent(std::uint8_t address) const;

		// The controller treats 0x30+n and 0xA0+n as one unit.
		static constexpr std::uint8_t DirectHalf(std::uint8_t candidate) { return static_cast<std::uint8_t>(candidate + DIRECT_HALF_OFFSET); }

	private:
		static constexpr std::uint8_t DIRECT_HALF_OFFSET{ 0xA0 - 0x30 };

		std::optional<std::uint8_t> m_AwaitingAnswerFrom{};
		bool m_IsAwaitingAnswerToProbe{ false };
		std::unordered_map<std::uint8_t, std::uint8_t> m_UnansweredProbes{};
		std::unordered_set<std::uint8_t> m_Answered{};
	};

}
// namespace AqualinkAutomate::Equipment
