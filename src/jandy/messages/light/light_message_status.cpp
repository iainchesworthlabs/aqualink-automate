#include <format>

#include <magic_enum/magic_enum.hpp>

#include "messages/light/light_message_status.h"
#include "logging/logging.h"

using namespace AqualinkAutomate::Logging;

namespace AqualinkAutomate::Messages
{

	LightMessage_Status::LightMessage_Status() noexcept :
		LightMessage(REPLY_ID),
		Interfaces::IMessageSignalRecv<LightMessage_Status>()
	{
	}


	LightStates LightMessage_Status::State() const
	{
		return m_State;
	}

	bool LightMessage_Status::IsOn() const
	{
		return LightStates::On == m_State;
	}

	uint8_t LightMessage_Status::Brightness() const
	{
		return m_Brightness;
	}

	std::string LightMessage_Status::ToString() const
	{
		return std::format("Packet: {} || Payload: State: {}, Brightness: {}%", LightMessage::ToString(), magic_enum::enum_name(m_State), m_Brightness);
	}

	bool LightMessage_Status::SerializeContents(std::vector<uint8_t>& message_bytes) const
	{
		return false;
	}

	bool LightMessage_Status::DeserializeContents(std::span<const uint8_t> message_bytes)
	{
		LogTrace(Channel::Messages, [&message_bytes]() { return std::format("Deserialising {} bytes from span into LightMessage_Status type", message_bytes.size()); });

		if (message_bytes.size() <= Index_State + JandyMessage::PACKET_FOOTER_LENGTH)
		{
			LogDebug(Channel::Messages, "LightMessage_Status is too short to have a state.");
			return false;
		}

		m_Brightness = message_bytes[Index_Brightness];
		m_State = (0 != (message_bytes[Index_State] & STATE_ON)) ? LightStates::On : LightStates::Off;

		return true;
	}

}
// namespace AqualinkAutomate::Messages
