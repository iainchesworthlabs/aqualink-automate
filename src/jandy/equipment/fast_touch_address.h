#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <unordered_map>

#include "devices/jandy_device_types.h"
#include "messages/jandy_message_ids.h"

namespace AqualinkAutomate::Equipment
{

	// Finds an AqualinkTouch address with no panel, for the one more emulated panel that makes page
	// commands faster beside a real iAqualink (--jandy-fast-touch-panel).
	//
	// The controller probes each address that can have a panel. An address is free if the controller
	// probed it several times and there was never an answer, and never sent it other messages.
	class FastTouchAddress
	{
	public:
		static constexpr std::uint8_t PROBES_WITH_NO_ANSWER{ 3 };

		// Not 0x33: a real iAqualink uses it. In order of preference.
		static constexpr std::array<std::uint8_t, 3> CANDIDATES{ 0x30, 0x31, 0x32 };

		// Give each message on the bus.
		void OnMessage(const Devices::JandyDeviceType& destination, Messages::JandyMessageIds id);

		bool IsFree(std::uint8_t address) const;

	private:
		static constexpr std::uint8_t IN_USE{ 0xFF };

		std::optional<std::uint8_t> m_Probed{};
		std::unordered_map<std::uint8_t, std::uint8_t> m_Unanswered{};
	};

}
// namespace AqualinkAutomate::Equipment
