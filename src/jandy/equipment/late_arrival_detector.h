#pragma once

#include <chrono>
#include <cstdint>
#include <deque>
#include <optional>
#include <string>
#include <unordered_map>

#include "interfaces/message_arrival.h"

namespace AqualinkAutomate::Equipment
{

	// Finds the messages that the link to the bus held back, so that the app does not answer them.
	// The controller waits approximately 50 ms for a reply. If a message reached the app 40 ms
	// late, the reply comes when the controller already polls the next address, and it can count as
	// a button there. A poll without an answer does no harm, because the controller polls again.
	//
	// The LateReplyGuard sees a late reply after the app sent it. This class prevents some of them:
	// the bus is almost never silent, so a silence that the bus cannot explain shows a delay:
	//
	//   1. In the middle of a message.
	//   2. Before a reply. A device replies immediately, or not at all.
	//   3. Between a reply and the next message of the controller.
	//   4. After a message without a reply, if it is much longer than usual for that address. For
	//      some messages, the controller always waits longer, for example at a page.
	//
	// It cannot see a delay between the app and the bus on the way out, or a delay that is shorter
	// than HELD_BACK.
	class LateArrivalDetector
	{
	public:
		using Clock = std::chrono::steady_clock;

		// On a good network link, a wait of up to 25 ms is usual: some adapters collect 8 bytes
		// before they send them.
		static constexpr std::chrono::milliseconds HELD_BACK{ 28 };

		// The messages behind a late one arrive together with it.
		static constexpr std::chrono::milliseconds SAME_BURST{ 20 };

		// Call this for each message on the bus. Gives the reason if it, or a message immediately
		// before it, was held back.
		std::optional<std::string> OnMessage(std::uint8_t destination, const Interfaces::MessageArrival& arrival);

		// The app replied to the last message. The controller then waits for a shorter time.
		void OnReplySent();

	private:
		static constexpr std::uint8_t MASTER{ 0x00 };
		static constexpr std::size_t REMEMBERED_SILENCES{ 8 };

		struct Contact
		{
			std::uint8_t address{ 0 };
			bool is_answered_by_us{ false };
		};

		std::optional<std::string> FindDelay(std::uint8_t destination, const Interfaces::MessageArrival& arrival);

		// The last message of the controller, until something replies to it.
		std::optional<Contact> m_Unanswered{};
		bool m_IsFirstMessage{ true };

		// The latest silences after each address, for polls that we answered and for others.
		std::unordered_map<std::uint16_t, std::deque<Clock::duration>> m_Silences{};

		std::optional<Clock::time_point> m_LastDelay{};
		std::string m_LastReason{};
	};

}
// namespace AqualinkAutomate::Equipment
