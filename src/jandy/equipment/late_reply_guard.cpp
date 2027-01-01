#include <algorithm>
#include <format>
#include <source_location>
#include <utility>

#include "equipment/late_reply_guard.h"
#include "profiling/factories/profiling_unit_factory.h"

namespace AqualinkAutomate::Equipment
{

	using Devices::Capabilities::ReplyLimit;

	namespace
	{
		// The addresses where the controller accepts a button. Heaters, pumps and iAqualinks are
		// not here: the controller sends messages to those also when there is no device.
		bool IsButtonPanel(Devices::DeviceClasses device_class)
		{
			using enum Devices::DeviceClasses;

			switch (device_class)
			{
			case RS_Keypad:
			case DualSpaSwitch:
			case SpaRemote:
			case OneTouch:
			case PDA:
			case RemotePowerCenter:
				return true;
			default:
				return false;
			}
		}
	}

	void LateReplyGuard::OnReplySent(std::uint8_t ack_type, std::uint8_t command, std::optional<Clock::time_point> sent_at)
	{
		m_ReplySentAt = sent_at;

		// {0, 0} means "nothing to say", and has no answer.
		if (const auto reply = static_cast<std::uint16_t>((ack_type << 8) | command); m_AdapterPolled && (0 != reply))
		{
			m_AwaitingAnswerTo = reply;
		}
		m_AdapterPolled = false;
	}

	std::optional<LateReplyGuard::Pause> LateReplyGuard::OnMessage(const Devices::JandyDeviceType& destination, Messages::JandyMessageIds id, bool is_our_address, Clock::time_point now)
	{
		auto zone = Factory::ProfilingUnitFactory::Instance().CreateZone("LateReplyGuard::OnMessage", std::source_location::current());

		if (Devices::DeviceClasses::AqualinkMaster == destination.Class())
		{
			// A reply: it belongs to the message immediately before it.
			if ((Messages::JandyMessageIds::Ack == id) && m_LastContact.has_value())
			{
				auto& replies = m_PanelReplies[m_LastContact->address];
				replies = static_cast<std::uint8_t>(std::min<int>(replies + 1, MAX_PANEL_REPLIES));
				m_LastContact.reset();
			}
			return std::nullopt;
		}

		// Both must see each message, because both keep a record.
		auto missed_answer = FindMissedAnswer(destination, id);
		auto silent_panel = FindSilentPanel(destination, id, is_our_address);

		const auto sent_at = std::exchange(m_ReplySentAt, std::nullopt);
		if (!missed_answer.has_value() && sent_at.has_value() && ((now - *sent_at) < SHORTEST_EXCHANGE))
		{
			missed_answer = std::format("the controller sent the next message (to 0x{:02x}) before our reply could reach it", destination.Id()());
		}

		if (ReplyLimit::Silent == Limit(now))
		{
			return std::nullopt;
		}
		if (silent_panel.has_value())
		{
			return GoSilent(std::move(*silent_panel), now);
		}
		if (!missed_answer.has_value())
		{
			return std::nullopt;
		}

		const auto previous = std::exchange(m_LastMissedAnswer, now);
		if (previous.has_value() && ((now - *previous) < REPEAT_PERIOD))
		{
			return GoSilent(std::move(*missed_answer), now);
		}
		m_EmptyOnlyUntil = now + FIRST_PAUSE;
		return Pause{ .limit = ReplyLimit::EmptyOnly, .reason = std::move(*missed_answer), .duration = FIRST_PAUSE };
	}

	Devices::Capabilities::ReplyLimit LateReplyGuard::Limit(Clock::time_point now) const
	{
		if (m_SilentUntil.has_value() && (now < *m_SilentUntil))
		{
			return ReplyLimit::Silent;
		}
		return (m_EmptyOnlyUntil.has_value() && (now < *m_EmptyOnlyUntil)) ? ReplyLimit::EmptyOnly : ReplyLimit::None;
	}

	std::optional<std::string> LateReplyGuard::FindMissedAnswer(const Devices::JandyDeviceType& destination, Messages::JandyMessageIds id)
	{
		const bool to_adapter = (Devices::DeviceClasses::SerialAdapter == destination.Class());
		const bool is_poll = (Messages::JandyMessageIds::Status == id) || (Messages::JandyMessageIds::Probe == id);
		m_AdapterPolled = to_adapter;

		if (!m_AwaitingAnswerTo.has_value() || (to_adapter && is_poll))
		{
			return std::nullopt;
		}

		const auto reply = *std::exchange(m_AwaitingAnswerTo, std::nullopt);
		if (to_adapter)
		{
			m_AnsweredBefore.insert(reply);
			return std::nullopt;
		}
		if (!m_AnsweredBefore.contains(reply))
		{
			return std::nullopt;
		}
		return std::format("the controller did not answer the Serial Adapter message {:02x} {:02x}", reply >> 8, reply & 0xFF);
	}

	std::optional<std::string> LateReplyGuard::FindSilentPanel(const Devices::JandyDeviceType& destination, Messages::JandyMessageIds id, bool is_our_address)
	{
		const auto previous = std::exchange(m_LastContact, Contact{
			.address = destination.Id()(),
			.is_panel_status = !is_our_address && (Messages::JandyMessageIds::Status == id) && IsButtonPanel(destination.Class()) });

		if (!previous.has_value() || !previous->is_panel_status)
		{
			return std::nullopt;
		}

		if (auto& replies = m_PanelReplies[previous->address]; replies >= KNOWN_PANEL_REPLIES)
		{
			--replies;
			return std::nullopt;
		}
		return std::format("the controller spoke to a panel at address 0x{:02x}, but nothing replies there", previous->address);
	}

	LateReplyGuard::Pause LateReplyGuard::GoSilent(std::string reason, Clock::time_point now)
	{
		const bool was_clean = !m_SilentUntil.has_value() || ((now - *m_SilentUntil) >= CLEAN_PERIOD);
		m_LastSilence = was_clean ? FIRST_PAUSE : std::min(m_LastSilence * 2, LONGEST_PAUSE);
		m_SilentUntil = now + m_LastSilence;
		m_EmptyOnlyUntil.reset();

		return { .limit = ReplyLimit::Silent, .reason = std::move(reason), .duration = m_LastSilence };
	}

}
// namespace AqualinkAutomate::Equipment
