#include <format>

#include "messages/jandy_message_ids.h"
#include "messages/pda/pda_message_highlight_chars.h"
#include "logging/logging.h"

using namespace AqualinkAutomate::Logging;

namespace AqualinkAutomate::Messages
{

	PDAMessage_HighlightChars::PDAMessage_HighlightChars() noexcept :
		PDAMessage(JandyMessageIds::PDA_HighlightChars),
		Interfaces::IMessageSignalRecv<PDAMessage_HighlightChars>()
	{
	}


	uint8_t PDAMessage_HighlightChars::LineId() const
	{
		return m_LineId;
	}

	uint8_t PDAMessage_HighlightChars::StartIndex() const
	{
		return m_StartIndex;
	}

	uint8_t PDAMessage_HighlightChars::StopIndex() const
	{
		return m_StopIndex;
	}

	bool PDAMessage_HighlightChars::IsOn() const
	{
		return m_IsOn;
	}

	std::string PDAMessage_HighlightChars::ToString() const
	{
		return std::format("Packet: {} || Payload: {}", PDAMessage::ToString(), std::format("Line: {}, Characters: {} to {}, On: {}", m_LineId, m_StartIndex, m_StopIndex, m_IsOn));
	}

	bool PDAMessage_HighlightChars::SerializeContents(std::vector<uint8_t>& message_bytes) const
	{
		return false;
	}

	bool PDAMessage_HighlightChars::DeserializeContents(std::span<const uint8_t> message_bytes)
	{
		LogTrace(Channel::Messages, [&] { return std::format("Deserialising {} bytes from span into PDAMessage_HighlightChars type", message_bytes.size()); });

		if (message_bytes.size() <= Index_LineId)
		{
			LogDebug(Channel::Messages, "PDAMessage_HighlightChars is too short to deserialise LineId.");
		}
		else if (message_bytes.size() <= Index_StartIndex)
		{
			LogDebug(Channel::Messages, "PDAMessage_HighlightChars is too short to deserialise StartIndex.");
		}
		else if (message_bytes.size() <= Index_StopIndex)
		{
			LogDebug(Channel::Messages, "PDAMessage_HighlightChars is too short to deserialise StopIndex.");
		}
		else
		{
			m_LineId = static_cast<uint8_t>(message_bytes[Index_LineId]);
			m_StartIndex = static_cast<uint8_t>(message_bytes[Index_StartIndex]);
			m_StopIndex = static_cast<uint8_t>(message_bytes[Index_StopIndex]);

			// The checksum and the end of the message follow, so a shorter message has no such byte.
			constexpr std::size_t FOOTER_LENGTH{ 3 };
			m_IsOn = (message_bytes.size() <= (Index_IsOn + FOOTER_LENGTH)) || (0x00 != message_bytes[Index_IsOn]);

			return true;
		}

		return false;
	}

}
// namespace AqualinkAutomate::Messages
