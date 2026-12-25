#pragma once

#include <chrono>
#include <cstdint>
#include <optional>
#include <string>
#include <unordered_map>
#include <unordered_set>

#include "devices/capabilities/reply_limit.h"
#include "devices/jandy_device_types.h"
#include "messages/jandy_message_ids.h"

namespace AqualinkAutomate::Equipment
{

	// Tells the app when to limit its replies, because its replies reach the bus too late.
	//
	// A reply does not name its sender: the controller gives it to the address that it polls at
	// that moment. A late reply thus counts as the reply of a different panel, and its value can
	// count as a button there. The app cannot see the delay between itself and the bus (for
	// example, in a network serial adapter), but it can see three results of it:
	//
	//   1. The controller moves on without an answer to a Serial Adapter message that it
	//      answered before.
	//   2. The controller sends a status message to a panel address where nothing replies. It
	//      heard a reply there, and that reply was possibly ours.
	//   3. The next message arrives so soon after our reply that the controller cannot have waited
	//      for the reply. This applies to the replies of each emulated device, not only the
	//      Serial Adapter. It does not show each late reply: a longer delay can hide it.
	//
	// The third result counts as a missed answer. One missed answer also occurs on a link that is
	// usually good (approximately one in 10 minutes on a network link). The app then sends only
	// empty replies for a time, which press no button. A silent panel, or a second missed answer
	// soon after the first, makes the app fully silent. Each such pause is twice as long as the one
	// before it, until there was no sign for some time. This makes a wrong button press less likely.
	// It cannot prevent the first late reply.
	//
	// The times are those when the app sends a reply and when it examines the next message. If the
	// network or the app holds messages back, the measured time is thus too long, and not too short.
	// If the next message comes together with the one that we answer, the controller sent it before
	// our reply existed, so the reply is late.
	class LateReplyGuard
	{
	public:
		using Clock = std::chrono::steady_clock;

		static constexpr std::chrono::seconds FIRST_PAUSE{ 60 };
		static constexpr std::chrono::seconds LONGEST_PAUSE{ 300 };
		static constexpr std::chrono::seconds CLEAN_PERIOD{ 600 };
		static constexpr std::chrono::seconds REPEAT_PERIOD{ 300 };

		// The time on the wire of our shortest reply (9 bytes) and the shortest message after it
		// (7 bytes), at 9600 baud with 10 bits for each byte: 16.7 ms. No link is faster.
		static constexpr std::chrono::milliseconds SHORTEST_EXCHANGE{ 16 };

		struct Pause
		{
			Devices::Capabilities::ReplyLimit limit;
			std::string reason;
			std::chrono::seconds duration;
		};

		// The app sent a reply. Call this after OnMessage for the message that it answers. Give no
		// time if the messages do not come from a real bus at its real speed (a recording).
		void OnReplySent(std::uint8_t ack_type, std::uint8_t command, std::optional<Clock::time_point> sent_at = std::nullopt);

		// The app received a message. Gives a value if a pause starts now.
		std::optional<Pause> OnMessage(const Devices::JandyDeviceType& destination, Messages::JandyMessageIds id, bool is_our_address, Clock::time_point now);

		Devices::Capabilities::ReplyLimit Limit(Clock::time_point now) const;

	private:
		// An address with at least this many replies has a real panel. Each missed reply takes
		// one away, so a panel that somebody disconnects does not start a pause.
		static constexpr std::uint8_t KNOWN_PANEL_REPLIES{ 3 };
		static constexpr std::uint8_t MAX_PANEL_REPLIES{ 20 };

		struct Contact
		{
			std::uint8_t address{ 0 };
			bool is_panel_status{ false };
		};

		std::optional<std::string> FindMissedAnswer(const Devices::JandyDeviceType& destination, Messages::JandyMessageIds id);
		std::optional<std::string> FindSilentPanel(const Devices::JandyDeviceType& destination, Messages::JandyMessageIds id, bool is_our_address);
		Pause GoSilent(std::string reason, Clock::time_point now);

		// Serial Adapter messages: only one that the controller answered before is a sign.
		// It never answers some of them.
		bool m_AdapterPolled{ false };
		std::optional<std::uint16_t> m_AwaitingAnswerTo{};
		std::unordered_set<std::uint16_t> m_AnsweredBefore{};

		std::optional<Clock::time_point> m_ReplySentAt{};

		std::optional<Contact> m_LastContact{};
		std::unordered_map<std::uint8_t, std::uint8_t> m_PanelReplies{};

		std::optional<Clock::time_point> m_LastMissedAnswer{};
		std::optional<Clock::time_point> m_EmptyOnlyUntil{};
		std::optional<Clock::time_point> m_SilentUntil{};
		std::chrono::seconds m_LastSilence{ 0 };
	};

}
// namespace AqualinkAutomate::Equipment
