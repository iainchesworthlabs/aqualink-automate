#include <algorithm>
#include <format>
#include <utility>

#include "equipment/late_reply_guard.h"

namespace AqualinkAutomate::Equipment
{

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

	void LateReplyGuard::OnReplySent(std::uint8_t ack_type, std::uint8_t command)
	{
		// {0, 0} means "nothing to say", and has no answer.
		if (const auto reply = static_cast<std::uint16_t>((ack_type << 8) | command); m_AdapterPolled && (0 != reply))
		{
			m_AwaitingAnswerTo = reply;
		}
		m_AdapterPolled = false;
	}

	std::optional<LateReplyGuard::Pause> LateReplyGuard::OnMessage(const Devices::JandyDeviceType& destination, Messages::JandyMessageIds id, bool is_our_address, Clock::time_point now)
	{
		auto problem = FindProblem(destination, id, is_our_address);
		if (!problem.has_value() || IsPaused(now))
		{
			return std::nullopt;
		}
		return StartPause(std::move(*problem), now);
	}

	bool LateReplyGuard::IsPaused(Clock::time_point now) const
	{
		return m_PausedUntil.has_value() && (now < *m_PausedUntil);
	}

	std::optional<std::string> LateReplyGuard::FindProblem(const Devices::JandyDeviceType& destination, Messages::JandyMessageIds id, bool is_our_address)
	{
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
		return missed_answer.has_value() ? std::move(missed_answer) : std::move(silent_panel);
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

	LateReplyGuard::Pause LateReplyGuard::StartPause(std::string reason, Clock::time_point now)
	{
		const bool was_clean = !m_PausedUntil.has_value() || ((now - *m_PausedUntil) >= CLEAN_PERIOD);
		m_LastDuration = was_clean ? FIRST_PAUSE : std::min(m_LastDuration * 2, LONGEST_PAUSE);
		m_PausedUntil = now + m_LastDuration;

		return { .reason = std::move(reason), .duration = m_LastDuration };
	}

}
// namespace AqualinkAutomate::Equipment
