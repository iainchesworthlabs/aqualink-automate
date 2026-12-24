#include <format>

#include "messages/heater/heater_message_status.h"
#include "messages/jandy_message_text_helpers.h"
#include "logging/logging.h"

using namespace AqualinkAutomate::Logging;

namespace AqualinkAutomate::Messages
{

	HeaterMessage_Status::HeaterMessage_Status() noexcept :
		HeaterMessage(JandyMessageIds::Heater_Status),
		Interfaces::IMessageSignalRecv<HeaterMessage_Status>()
	{
	}


	uint8_t HeaterMessage_Status::StateBits() const
	{
		return m_StateBits;
	}

	uint8_t HeaterMessage_Status::FaultBits() const
	{
		return m_FaultBits;
	}

	std::string HeaterMessage_Status::ToString() const
	{
		return std::format("Packet: {} || Payload: State: 0x{:02x}, Faults: 0x{:02x}", HeaterMessage::ToString(), m_StateBits, m_FaultBits);
	}

	bool HeaterMessage_Status::SerializeContents(std::vector<uint8_t>& message_bytes) const
	{
		message_bytes.emplace_back(m_StateBits);
		message_bytes.emplace_back(0x00); // Byte [5] is the LX heater's measured temperature; 0 from the others
		message_bytes.emplace_back(m_FaultBits);

		return true;
	}

	bool HeaterMessage_Status::DeserializeContents(std::span<const uint8_t> message_bytes)
	{
		LogTrace(Channel::Messages, [&message_bytes]() { return std::format("Deserialising {} bytes from span into HeaterMessage_Status type", message_bytes.size()); });

		if (!Text::RequireIndex(message_bytes, Index_StateBits, "HeaterMessage_Status", "StateBits"))
		{
			return false;
		}

		if (!Text::RequireIndex(message_bytes, Index_FaultBits, "HeaterMessage_Status", "FaultBits"))
		{
			return false;
		}

		m_StateBits = Text::ReadU8(message_bytes, Index_StateBits);
		m_FaultBits = Text::ReadU8(message_bytes, Index_FaultBits);

		return true;
	}

}
// namespace AqualinkAutomate::Messages
