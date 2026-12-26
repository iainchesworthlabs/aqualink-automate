#include <algorithm>
#include <format>
#include <string_view>
#include <utility>

#include "equipment/late_arrival_detector.h"

namespace AqualinkAutomate::Equipment
{

	namespace
	{
		std::string Describe(std::string_view where, LateArrivalDetector::Clock::duration silence)
		{
			return std::format("{} ms of silence {}", std::chrono::duration_cast<std::chrono::milliseconds>(silence).count(), where);
		}
	}

	std::optional<std::string> LateArrivalDetector::OnMessage(std::uint8_t destination, const Interfaces::MessageArrival& arrival)
	{
		if (auto delay = FindDelay(destination, arrival); delay.has_value())
		{
			m_LastDelay = arrival.last_byte;
			m_LastReason = std::move(*delay);
		}

		return (m_LastDelay.has_value() && ((arrival.last_byte - *m_LastDelay) <= SAME_BURST)) ? std::optional{ m_LastReason } : std::nullopt;
	}

	void LateArrivalDetector::OnReplySent()
	{
		if (m_Unanswered.has_value())
		{
			m_Unanswered->is_answered_by_us = true;
		}
	}

	std::optional<std::string> LateArrivalDetector::FindDelay(std::uint8_t destination, const Interfaces::MessageArrival& arrival)
	{
		const bool is_first = std::exchange(m_IsFirstMessage, false);
		const bool is_reply = (MASTER == destination);
		const auto previous = std::exchange(m_Unanswered, is_reply ? std::nullopt : std::optional{ Contact{ .address = destination } });
		const auto silence = arrival.silence_before;

		bool is_too_long = (silence >= HELD_BACK);
		if (!is_reply && previous.has_value())
		{
			auto& usual = m_Silences[static_cast<std::uint16_t>((previous->address << 1) | (previous->is_answered_by_us ? 1 : 0))];
			is_too_long = !usual.empty() && (silence >= (std::ranges::max(usual) + HELD_BACK));

			usual.push_back(silence);
			if (usual.size() > REMEMBERED_SILENCES)
			{
				usual.pop_front();
			}
		}

		if (arrival.longest_gap >= HELD_BACK)
		{
			return Describe("in the middle of a message", arrival.longest_gap);
		}
		if (is_too_long && !is_first)
		{
			return Describe(is_reply ? "before a reply" : "between two messages", silence);
		}
		return std::nullopt;
	}

}
// namespace AqualinkAutomate::Equipment
