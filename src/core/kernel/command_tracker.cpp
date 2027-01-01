#include "kernel/command_tracker.h"

#include <algorithm>
#include <format>
#include <source_location>
#include <utility>

#include <boost/uuid/random_generator.hpp>
#include <boost/uuid/uuid_io.hpp>
#include <magic_enum/magic_enum.hpp>

#include "logging/logging.h"
#include "profiling/factories/profiling_unit_factory.h"

using namespace AqualinkAutomate::Logging;

namespace AqualinkAutomate::Kernel
{

	std::string CommandTracker::Track(Request request, SteadyTimePoint now)
	{
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("CommandTracker::Track", std::source_location::current());

		if (!request.target.empty())
		{
			for (auto& entry : m_Entries)
			{
				if ((CommandState::Queued == entry.command.state) && (entry.request.target == request.target))
				{
					Finish(entry, entry.command.sent_at.has_value() ? CommandState::Unconfirmed : CommandState::Failed, "a newer command replaced it");
				}
			}
		}

		Entry entry;
		entry.command.id = boost::uuids::to_string(boost::uuids::random_generator()());
		entry.command.description = request.description;
		entry.command.queued_at = std::chrono::system_clock::now();
		entry.request = std::move(request);
		entry.deadline = now + SEND_TIMEOUT;

		const std::string id{ entry.command.id };
		m_LastCommandId = id;
		m_Entries.push_back(std::move(entry));

		while (m_Entries.size() > MAX_COMMANDS)
		{
			m_Entries.pop_front();
		}

		AnnounceFinished();
		return id;
	}

	const std::string& CommandTracker::LastCommandId() const
	{
		return m_LastCommandId;
	}

	std::optional<TrackedCommand> CommandTracker::Find(std::string_view id) const
	{
		const auto it = std::ranges::find_if(m_Entries, [id](const Entry& entry) { return entry.command.id == id; });
		return (m_Entries.end() == it) ? std::nullopt : std::make_optional(it->command);
	}

	bool CommandTracker::Resume(std::string_view target)
	{
		const auto it = std::ranges::find_if(m_Entries, [target](const Entry& entry)
			{
				return (entry.request.target == target) && (CommandState::Queued == entry.command.state) && (nullptr != entry.request.is_held_by_panel);
			});
		if (m_Entries.end() == it)
		{
			return false;
		}

		m_LastCommandId = it->command.id;
		return true;
	}

	bool CommandTracker::IsAwaitingSend(std::string_view id) const
	{
		const auto command = Find(id);
		return command.has_value() && (CommandState::Queued == command->state) && !command->sent_at.has_value();
	}

	void CommandTracker::NotifySent(std::string_view id, SteadyTimePoint now)
	{
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("CommandTracker::NotifySent", std::source_location::current());

		auto* entry = FindUnfinished(id);
		if ((nullptr == entry) || entry->command.sent_at.has_value())
		{
			return;
		}

		entry->command.sent_at = std::chrono::system_clock::now();
		entry->deadline = now + CONFIRM_TIMEOUT;
		if (entry->request.is_held_by_panel)
		{
			entry->hold_check_at = now + HOLD_CHECK_DELAY;
		}

		if (entry->request.sent_is_confirmation)
		{
			Finish(*entry, CommandState::Applied, {});
		}
		else if (!entry->request.evidence)
		{
			Finish(*entry, CommandState::Unconfirmed, "sent; the panel does not report the result of this command");
		}

		AnnounceFinished();
	}

	void CommandTracker::NotifyAbandoned(std::string_view id, std::string reason)
	{
		if (auto* entry = FindUnfinished(id); nullptr != entry)
		{
			Finish(*entry, CommandState::Failed, std::move(reason));
		}

		AnnounceFinished();
	}

	void CommandTracker::NotifyApplied(std::string_view id)
	{
		if (auto* entry = FindUnfinished(id); (nullptr != entry) && entry->command.sent_at.has_value())
		{
			Finish(*entry, CommandState::Applied, {});
		}

		AnnounceFinished();
	}

	void CommandTracker::Poll(SteadyTimePoint now)
	{
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("CommandTracker::Poll", std::source_location::current());

		for (auto& entry : m_Entries)
		{
			if (CommandState::Queued != entry.command.state)
			{
				continue;
			}

			const auto& sent_at = entry.command.sent_at;
			const bool may_be_confirmed = entry.request.evidence && (sent_at.has_value() || !entry.request.evidence_only_after_sent);
			const auto since = entry.request.evidence_only_after_sent ? (sent_at.value_or(entry.command.queued_at) + EDIT_SETTLE_TIME) : entry.command.queued_at;

			if (may_be_confirmed && entry.request.evidence(since))
			{
				Finish(entry, CommandState::Applied, {});
			}
			else if (entry.hold_check_at.has_value() && (now >= entry.hold_check_at.value()))
			{
				entry.hold_check_at.reset();
				if (entry.request.is_held_by_panel())
				{
					entry.command.detail = entry.request.hold_detail;
					entry.deadline = now + HOLD_TIMEOUT;
				}
			}
			else if (now >= entry.deadline)
			{
				Finish(entry, CommandState::Unconfirmed, sent_at.has_value()
					? "sent; the panel did not report the new state in time"
					: "the controller did not report that it sent the command");
			}
		}

		AnnounceFinished();
	}

	CommandTracker::Entry* CommandTracker::FindUnfinished(std::string_view id)
	{
		const auto it = std::ranges::find_if(m_Entries, [id](const Entry& entry) { return (entry.command.id == id) && (CommandState::Queued == entry.command.state); });
		return (m_Entries.end() == it) ? nullptr : &(*it);
	}

	void CommandTracker::Finish(Entry& entry, CommandState state, std::string detail)
	{
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("CommandTracker::Finish", std::source_location::current());

		entry.command.state = state;
		entry.command.detail = std::move(detail);
		entry.command.finished_at = std::chrono::system_clock::now();
		entry.request.evidence = nullptr;
		entry.request.is_held_by_panel = nullptr;
		if (const auto on_failed = std::exchange(entry.request.on_failed, nullptr); on_failed && (CommandState::Failed == state))
		{
			on_failed();
		}

		if (CommandState::Applied == state)
		{
			LogInfo(Channel::Devices, std::format("Command '{}' was applied", entry.command.description));
		}
		else
		{
			LogWarning(Channel::Devices, std::format("Command '{}' ended as {}: {}", entry.command.description, magic_enum::enum_name(state), entry.command.detail));
		}

		m_ToAnnounce.push_back(entry.command);
	}

	void CommandTracker::AnnounceFinished()
	{
		// Only once no loop is walking m_Entries: a subscriber may call Track().
		for (const auto& command : std::exchange(m_ToAnnounce, {}))
		{
			CommandFinishedSignal(command);
		}
	}

}
// namespace AqualinkAutomate::Kernel
