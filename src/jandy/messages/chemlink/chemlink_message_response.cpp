#include <format>

#include "messages/chemlink/chemlink_message_response.h"
#include "messages/jandy_message_ids.h"
#include "messages/jandy_message_text_helpers.h"
#include "logging/logging.h"

using namespace AqualinkAutomate::Logging;

namespace AqualinkAutomate::Messages
{

	ChemlinkMessage_Response::ChemlinkMessage_Response() noexcept :
		ChemlinkMessage(JandyMessageIds::Chemlink_Response),
		Interfaces::IMessageSignalRecv<ChemlinkMessage_Response>()
	{
	}


	uint8_t ChemlinkMessage_Response::Command() const
	{
		return m_Command;
	}

	const std::optional<uint16_t>& ChemlinkMessage_Response::ORPMillivolts() const
	{
		return m_ORPMillivolts;
	}

	const std::optional<float>& ChemlinkMessage_Response::pH() const
	{
		return m_pH;
	}

	std::string ChemlinkMessage_Response::ToString() const
	{
		return std::format("Packet: {} || Payload: Command: 0x{:02x}, ORP: {}, pH: {}", ChemlinkMessage::ToString(), m_Command, m_ORPMillivolts.has_value() ? std::format("{} mV", m_ORPMillivolts.value()) : "none", m_pH.has_value() ? std::format("{:.1f}", m_pH.value()) : "none");
	}

	bool ChemlinkMessage_Response::SerializeContents(std::vector<uint8_t>& message_bytes) const
	{
		return false;
	}

	bool ChemlinkMessage_Response::DeserializeContents(std::span<const uint8_t> message_bytes)
	{
		LogTrace(Channel::Messages, [&message_bytes]() { return std::format("Deserialising {} bytes from span into ChemlinkMessage_Response type", message_bytes.size()); });

		m_ORPMillivolts.reset();
		m_pH.reset();

		if (!Text::RequireIndex(message_bytes, Index_Command, "ChemlinkMessage_Response", "Command"))
		{
			return false;
		}

		constexpr uint16_t ORP_SCALE{ 10 };
		constexpr float PH_SCALE{ 10.0F };

		m_Command = Text::ReadU8(message_bytes, Index_Command);
		if ((COMMAND_READINGS == m_Command) && (message_bytes.size() > Index_pH + JandyMessage::PACKET_FOOTER_LENGTH))
		{
			m_ORPMillivolts = static_cast<uint16_t>(Text::ReadU8(message_bytes, Index_ORP) * ORP_SCALE);
			m_pH = static_cast<float>(Text::ReadU8(message_bytes, Index_pH)) / PH_SCALE;
		}

		return true;
	}

}
// namespace AqualinkAutomate::Messages
