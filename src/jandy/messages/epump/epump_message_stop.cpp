#include "messages/epump/epump_message_stop.h"
#include "messages/jandy_message_ids.h"

namespace AqualinkAutomate::Messages
{

	EPumpMessage_Stop::EPumpMessage_Stop() noexcept :
		EPumpMessage(JandyMessageIds::EPUMP_Stop),
		Interfaces::IMessageSignalRecv<EPumpMessage_Stop>()
	{
	}

	std::string EPumpMessage_Stop::ToString() const
	{
		return EPumpMessage::ToString();
	}

	bool EPumpMessage_Stop::SerializeContents([[maybe_unused]] std::vector<uint8_t>& message_bytes) const
	{
		return false;
	}

	bool EPumpMessage_Stop::DeserializeContents([[maybe_unused]] std::span<const uint8_t> message_bytes)
	{
		return true;
	}

}
// namespace AqualinkAutomate::Messages
