#pragma once

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include <boost/signals2.hpp>

namespace AqualinkAutomate::Kernel
{

	// The life of one command. A dispatcher's "Success" only means that a controller ACCEPTED the
	// command; this says what became of it afterwards.
	enum class CommandState : std::uint8_t
	{
		Queued,        // accepted; not yet known to have taken effect
		Applied,       // the panel itself reported the requested state
		Unconfirmed,   // sent (or may have been), but the panel never reported the requested state
		Failed         // never sent: the controller gave up on it, or a newer command replaced it
	};

	struct TrackedCommand
	{
		std::string id;
		std::string description;                                              // e.g. "toggle 'Pool Light'"
		CommandState state{ CommandState::Queued };
		std::string detail;                                                   // why it is Unconfirmed / Failed
		std::chrono::system_clock::time_point queued_at;
		std::optional<std::chrono::system_clock::time_point> sent_at;
		std::optional<std::chrono::system_clock::time_point> finished_at;     // set once the state is final
	};

	// Follows accepted commands to a final state.
	//
	// Controllers report when a command left for the wire (NotifySent) or was given up on
	// (NotifyAbandoned). Whether it took EFFECT is decided only by evidence: a predicate over state
	// the panel reported, never over anything the app wrote optimistically, or by a controller that
	// saw the panel report the result (NotifyConfirmed). The tracker observes; it
	// never resends, because a repeated toggle would undo the first.
	//
	// Single-threaded like the hubs: call everything from the main loop thread.
	class CommandTracker
	{
	public:
		using SteadyTimePoint = std::chrono::steady_clock::time_point;

		// Does panel-reported state show the command's effect? `since` is the earliest time from
		// which a report can count.
		using Evidence = std::function<bool(std::chrono::system_clock::time_point since)>;

		struct Request
		{
			std::string description;

			// What the command acts on. A newer command for the same target ends an unfinished older
			// one, whose effect can no longer be told apart. Empty = never superseded.
			std::string target;

			// Null when the panel reports nothing that could confirm the command.
			Evidence evidence;

			// The screen shows the new value while it is still being edited, so only a report made
			// after the edit was sent (plus EDIT_SETTLE_TIME) counts.
			bool evidence_only_after_sent{ false };

			// Asked once, HOLD_CHECK_DELAY after the command was sent, if there is no evidence yet:
			// does the panel hold the command back for a known reason? Then the command stays
			// unfinished for HOLD_TIMEOUT, and `hold_detail` says why.
			std::function<bool()> is_held_by_panel;
			std::string hold_detail;

			// Called if the command ends as Failed, so that the caller can remove a value that it showed
			// before the panel confirmed it.
			std::function<void()> on_failed;

			// The controller verifies this command itself, by re-reading the panel, before it reports
			// it as sent. NotifySent is then the confirmation.
			bool sent_is_confirmation{ false };
		};

		// How long the panel has to report the new state after the command was sent.
		static constexpr std::chrono::seconds CONFIRM_TIMEOUT{ 60 };

		// Longer than a panel's heater cooldown (almost 10 minutes in a recording).
		static constexpr std::chrono::seconds HOLD_CHECK_DELAY{ 15 };
		static constexpr std::chrono::seconds HOLD_TIMEOUT{ 900 };

		// Backstop for a controller that reports neither sent nor abandoned. Longer than the longest
		// menu walk a controller allows itself.
		static constexpr std::chrono::seconds SEND_TIMEOUT{ 300 };

		static constexpr std::chrono::seconds EDIT_SETTLE_TIME{ 2 };

		// Finished commands kept for lookup; the oldest are forgotten beyond this.
		static constexpr std::size_t MAX_COMMANDS{ 64 };

		// Fired once per command, when it reaches a final state. A subscriber may start another command.
		mutable boost::signals2::signal<void(const TrackedCommand&)> CommandFinishedSignal;

		// Start tracking an accepted command; returns its id.
		std::string Track(Request request, SteadyTimePoint now = std::chrono::steady_clock::now());

		// The command most recently passed to Track(). Command dispatch is synchronous, so straight
		// after a successful dispatch this is the id of that command.
		const std::string& LastCommandId() const;

		std::optional<TrackedCommand> Find(std::string_view id) const;

		// Make the unfinished command for this target that the panel can hold back the "last" one, for
		// a repeat of the same request that must not be sent again. False if there is none.
		bool Resume(std::string_view target);

		// Has the command been neither sent nor finished?
		bool IsAwaitingSend(std::string_view id) const;

		void NotifySent(std::string_view id, SteadyTimePoint now = std::chrono::steady_clock::now());
		void NotifyAbandoned(std::string_view id, std::string reason);

		// The controller saw the panel show the new value after it saved it. This is the evidence for
		// a command that `evidence` cannot prove, for example because no other report follows.
		void NotifyConfirmed(std::string_view id);

		// Check the evidence and the deadlines of every unfinished command. Called from the main loop.
		void Poll(SteadyTimePoint now = std::chrono::steady_clock::now());

	private:
		struct Entry
		{
			TrackedCommand command;
			Request request;
			SteadyTimePoint deadline;
			std::optional<SteadyTimePoint> hold_check_at;
		};

		Entry* FindUnfinished(std::string_view id);
		void Finish(Entry& entry, CommandState state, std::string detail);
		void AnnounceFinished();

	private:
		std::deque<Entry> m_Entries;   // oldest first
		std::vector<TrackedCommand> m_ToAnnounce;
		std::string m_LastCommandId;
	};

}
// namespace AqualinkAutomate::Kernel
