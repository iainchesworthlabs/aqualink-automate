#pragma once

#include <chrono>
#include <cstddef>
#include <deque>
#include <memory>
#include <string>

#include <nlohmann/json_fwd.hpp>

namespace AqualinkAutomate::Kernel { class CommandTracker; }

namespace AqualinkAutomate::Devices::Capabilities
{

	// Protocol-agnostic recent-command log. A controller that can be commanded
	// (actuate equipment, set a setpoint, drive the chlorinator, navigate pages, ...)
	// mixes this in so the UI can show "what it recently did". The CommandDispatcher
	// records each dispatched command -- and its outcome -- on the controller it routed
	// to, at the single command chokepoint, so every command-capable controller gets a
	// uniform history without per-device plumbing. Shared by all protocols, hence it
	// lives in the core library (mirrors Restartable).
	//
	// The mixin is a plain data holder (non-polymorphic); call sites reach it by a
	// dynamic_cast from a polymorphic capability interface on the same object, so it
	// needs no virtuals of its own.
	class CommandHistory
	{
	public:
		// Newest-last ring-buffer bound; the oldest entries are evicted past this.
		static constexpr std::size_t MAX_ENTRIES = 16U;

		struct Entry
		{
			std::chrono::system_clock::time_point timestamp;
			std::string description;   // e.g. "toggle 'Pool Light'"
			std::string outcome;       // CommandResult enumerator name, e.g. "Success"
			std::string command_id;    // CommandTracker id; empty for a command that was not accepted
		};

		// Append a command to the history (FIFO eviction once MAX_ENTRIES is exceeded).
		void RecordCommand(std::string description, std::string outcome);

		// Append an ACCEPTED command that `tracker` follows to its final state.
		void RecordTrackedCommand(std::string description, std::string outcome, std::shared_ptr<Kernel::CommandTracker> tracker, std::string command_id);

		// JSON array (oldest first) of { ts, age_seconds, description, outcome }, where
		// ts is Unix epoch seconds and age_seconds is measured against the current time.
		// A tracked command also carries { command_id, state, detail }, read live from the tracker.
		nlohmann::json DescribeRecentCommands() const;

	protected:
		// The controller calls these as its commands leave, or fail to leave, for the wire. Commands
		// leave in the order they were accepted, so each report is about the oldest unsent one.
		// Returns the id of that command; empty if no command is unsent.
		std::string ReportCommandSent();

		// The panel showed the result of the command that ReportCommandSent() was last about.
		void ReportCommandConfirmed();
		void ReportCommandAbandoned(const std::string& reason);
		void ReportAllCommandsAbandoned(const std::string& reason);

		// The panel reported the new state for this command, after the controller sent it.
		void ReportCommandApplied(const std::string& command_id);

		// Only ever destroyed as part of the owning device, never through this base.
		~CommandHistory() = default;

	private:
		const Entry* OldestUnsent() const;

		std::deque<Entry> m_Entries;
		std::shared_ptr<Kernel::CommandTracker> m_Tracker;
		std::string m_LastSentId;
	};

}
// namespace AqualinkAutomate::Devices::Capabilities
