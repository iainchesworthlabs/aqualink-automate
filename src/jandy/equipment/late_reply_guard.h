#pragma once

#include <chrono>
#include <cstdint>
#include <optional>
#include <string>
#include <unordered_map>
#include <unordered_set>

#include "devices/jandy_device_types.h"
#include "messages/jandy_message_ids.h"

namespace AqualinkAutomate::Equipment
{

	// Tells the app when to stop replying, because its replies reach the bus too late.
	//
	// A reply does not name its sender: the controller gives it to the address that it polls at
	// that moment. A late reply thus counts as the reply of a different panel, and its value can
	// count as a button there. The app cannot see the delay between itself and the bus (for
	// example, in a network serial adapter), but it can see two results of it:
	//
	//   1. The controller moves on without an answer to a Serial Adapter message that it
	//      answered before.
	//   2. The controller sends a status message to a panel address where nothing replies. It
	//      heard a reply there, and that reply was possibly ours.
	//
	// Either one starts a pause. Each pause is twice as long as the one before it, until the bus
	// has had no such sign for an hour. This makes a wrong button press less likely. It cannot
	// prevent the first late reply.
	class LateReplyGuard
	{
	public:
		using Clock = std::chrono::steady_clock;

		static constexpr std::chrono::seconds FIRST_PAUSE{ 60 };
		static constexpr std::chrono::seconds LONGEST_PAUSE{ 900 };
		static constexpr std::chrono::seconds CLEAN_PERIOD{ 3600 };

		struct Pause
		{
			std::string reason;
			std::chrono::seconds duration;
		};

		// The app sent a reply. Call this after OnMessage for the message that it answers.
		void OnReplySent(std::uint8_t ack_type, std::uint8_t command);

		// The app received a message. Gives a value if a pause starts now.
		std::optional<Pause> OnMessage(const Devices::JandyDeviceType& destination, Messages::JandyMessageIds id, bool is_our_address, Clock::time_point now);

		bool IsPaused(Clock::time_point now) const;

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

		std::optional<std::string> FindProblem(const Devices::JandyDeviceType& destination, Messages::JandyMessageIds id, bool is_our_address);
		std::optional<std::string> FindMissedAnswer(const Devices::JandyDeviceType& destination, Messages::JandyMessageIds id);
		std::optional<std::string> FindSilentPanel(const Devices::JandyDeviceType& destination, Messages::JandyMessageIds id, bool is_our_address);
		Pause StartPause(std::string reason, Clock::time_point now);

		// Serial Adapter messages: only one that the controller answered before is a sign.
		// It never answers some of them.
		bool m_AdapterPolled{ false };
		std::optional<std::uint16_t> m_AwaitingAnswerTo{};
		std::unordered_set<std::uint16_t> m_AnsweredBefore{};

		std::optional<Contact> m_LastContact{};
		std::unordered_map<std::uint8_t, std::uint8_t> m_PanelReplies{};

		std::chrono::seconds m_LastDuration{ 0 };
		std::optional<Clock::time_point> m_PausedUntil{};
	};

}
// namespace AqualinkAutomate::Equipment
