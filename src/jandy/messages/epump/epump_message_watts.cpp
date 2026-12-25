#include <format>

#include "messages/epump/epump_message_watts.h"
#include "messages/jandy_message_ids.h"
#include "messages/jandy_message_text_helpers.h"
#include "logging/logging.h"

using namespace AqualinkAutomate::Logging;

namespace AqualinkAutomate::Messages
{

	EPumpMessage_Watts::EPumpMessage_Watts() noexcept :
		EPumpMessage(JandyMessageIds::EPUMP_Watts),
		Interfaces::IMessageSignalRecv<EPumpMessage_Watts>()
	{
	}


	uint8_t EPumpMessage_Watts::Selector() const
	{
		return m_Selector;
	}

	std::string EPumpMessage_Watts::ToString() const
	{
		return std::format("Packet: {} || Payload: Selector: {}", EPumpMessage::ToString(), m_Selector);
	}

	bool EPumpMessage_Watts::SerializeContents(std::vector<uint8_t>& message_bytes) const
	{
		return false;
	}

	bool EPumpMessage_Watts::DeserializeContents(std::span<const uint8_t> message_bytes)
	{
		LogTrace(Channel::Messages, [&message_bytes]() { return std::format("Deserialising {} bytes from span into EPumpMessage_Watts type", message_bytes.size()); });

		if (!Text::RequireIndex(message_bytes, Index_Selector + JandyMessage::PACKET_FOOTER_LENGTH, "EPumpMessage_Watts", "Selector"))
		{
			return false;
		}

		m_Selector = Text::ReadU8(message_bytes, Index_Selector);

		return true;
	}

}
// namespace AqualinkAutomate::Messages
