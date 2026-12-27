#include "devices/capabilities/command_history.h"

#include <algorithm>
#include <utility>

#include <magic_enum/magic_enum.hpp>
#include <nlohmann/json.hpp>

#include "kernel/command_tracker.h"

namespace AqualinkAutomate::Devices::Capabilities
{

	void CommandHistory::RecordCommand(std::string description, std::string outcome)
	{
		RecordTrackedCommand(std::move(description), std::move(outcome), nullptr, {});
	}

	void CommandHistory::RecordTrackedCommand(std::string description, std::string outcome, std::shared_ptr<Kernel::CommandTracker> tracker, std::string command_id)
	{
		if (nullptr != tracker)
		{
			m_Tracker = std::move(tracker);
		}

		m_Entries.emplace_back(std::chrono::system_clock::now(), std::move(description), std::move(outcome), std::move(command_id));

		while (m_Entries.size() > MAX_ENTRIES)
		{
			m_Entries.pop_front();
		}
	}

	const CommandHistory::Entry* CommandHistory::OldestUnsent() const
	{
		if (nullptr == m_Tracker)
		{
			return nullptr;
		}

		const auto it = std::ranges::find_if(m_Entries, [this](const Entry& entry) { return m_Tracker->IsAwaitingSend(entry.command_id); });
		return (m_Entries.end() == it) ? nullptr : &(*it);
	}

	std::string CommandHistory::ReportCommandSent()
	{
		const auto* entry = OldestUnsent();
		if (nullptr == entry)
		{
			return {};
		}

		// A subscriber can start a command, which changes m_Entries.
		const auto command_id = entry->command_id;
		m_LastSentId = command_id;
		m_Tracker->NotifySent(command_id);
		return command_id;
	}

	void CommandHistory::ReportCommandConfirmed()
	{
		if (!m_LastSentId.empty())
		{
			ReportCommandApplied(std::exchange(m_LastSentId, {}));
		}
	}

	void CommandHistory::ReportCommandAbandoned(const std::string& reason)
	{
		if (const auto* entry = OldestUnsent(); nullptr != entry)
		{
			m_Tracker->NotifyAbandoned(entry->command_id, reason);
		}
	}

	void CommandHistory::ReportAllCommandsAbandoned(const std::string& reason)
	{
		// Each report ends the entry it is about, so this visits every unsent command once.
		while (nullptr != OldestUnsent())
		{
			ReportCommandAbandoned(reason);
		}
	}

	void CommandHistory::ReportCommandApplied(const std::string& command_id)
	{
		if (nullptr != m_Tracker)
		{
			m_Tracker->NotifyApplied(command_id);
		}
	}

	nlohmann::json CommandHistory::DescribeRecentCommands() const
	{
		const auto now = std::chrono::system_clock::now();

		nlohmann::json commands = nlohmann::json::array();

		for (const auto& entry : m_Entries)
		{
			const auto ts_seconds = std::chrono::duration_cast<std::chrono::seconds>(entry.timestamp.time_since_epoch()).count();
			const auto age_seconds = std::chrono::duration_cast<std::chrono::seconds>(now - entry.timestamp).count();

			commands.push_back(nlohmann::json{
				{ "ts", ts_seconds },
				{ "age_seconds", (age_seconds < 0) ? 0 : age_seconds },
				{ "description", entry.description },
				{ "outcome", entry.outcome },
			});

			if (const auto command = (nullptr != m_Tracker) ? m_Tracker->Find(entry.command_id) : std::nullopt; command.has_value())
			{
				commands.back()["command_id"] = command->id;
				commands.back()["state"] = std::string(magic_enum::enum_name(command->state));
				commands.back()["detail"] = command->detail;
			}
		}

		return commands;
	}

}
// namespace AqualinkAutomate::Devices::Capabilities
