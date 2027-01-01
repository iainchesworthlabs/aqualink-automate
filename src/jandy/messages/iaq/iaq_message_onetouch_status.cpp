#include <format>

#include "messages/iaq/iaq_message_onetouch_status.h"
#include "messages/jandy_message_ids.h"
#include "messages/jandy_message_text_helpers.h"
#include "logging/logging.h"

using namespace AqualinkAutomate::Logging;

namespace AqualinkAutomate::Messages
{

	IAQMessage_OneTouchStatus::IAQMessage_OneTouchStatus() noexcept :
		IAQMessage(JandyMessageIds::IAQ_OneTouchStatus),
		Interfaces::IMessageSignalRecv<IAQMessage_OneTouchStatus>()
	{
	}


	const std::vector<uint8_t>& IAQMessage_OneTouchStatus::RawPayload() const
	{
		return m_RawPayload;
	}

	const std::vector<IAQMessage_OneTouchStatus::ButtonInfo>& IAQMessage_OneTouchStatus::Buttons() const
	{
		return m_Buttons;
	}

	std::string IAQMessage_OneTouchStatus::ToString() const
	{
		std::string buttons;
		for (const auto& button : m_Buttons)
		{
			buttons += std::format("{}{}: {}", buttons.empty() ? "" : ", ", button.name, button.is_on ? "On" : "Off");
		}

		return std::format("Packet: {} || Payload: {} raw bytes, Buttons: [{}]", IAQMessage::ToString(), m_RawPayload.size(), buttons);
	}

	bool IAQMessage_OneTouchStatus::SerializeContents(std::vector<uint8_t>& message_bytes) const
	{
		return false;
	}

	bool IAQMessage_OneTouchStatus::DeserializeContents(std::span<const uint8_t> message_bytes)
	{
		LogTrace(Channel::Messages, [&] { return std::format("Deserialising {} bytes from span into IAQMessage_OneTouchStatus type", message_bytes.size()); });

		if (message_bytes.size() > 4 + 3)
		{
			m_RawPayload.assign(message_bytes.begin() + 4, message_bytes.end() - 3);
			m_Buttons = ParseButtons(m_RawPayload);
		}

		return true;
	}

	std::vector<IAQMessage_OneTouchStatus::ButtonInfo> IAQMessage_OneTouchStatus::ParseButtons(std::span<const uint8_t> payload)
	{
		constexpr std::size_t BUTTON_HEADER_LENGTH{ 2 };   // the state, and the length of the name

		std::vector<ButtonInfo> buttons;

		const std::size_t count = payload[0];
		if (payload.size() < 1 + count)
		{
			return {};
		}

		const auto ids = payload.subspan(1, count);
		auto remaining = payload.subspan(1 + count);

		buttons.reserve(count);
		for (const auto id : ids)
		{
			if (remaining.size() < BUTTON_HEADER_LENGTH || remaining.size() < BUTTON_HEADER_LENGTH + remaining[1])
			{
				return {};
			}

			ButtonInfo button{ .id = id, .is_on = (0x00 != remaining[0]), .name = {} };
			Text::AppendSanitisedAscii(button.name, remaining.subspan(BUTTON_HEADER_LENGTH, remaining[1]));
			remaining = remaining.subspan(BUTTON_HEADER_LENGTH + remaining[1]);
			buttons.push_back(std::move(button));
		}

		// Newer panels also send a different list in this message, with one ID and many names. Its
		// layout is not known, so accept only a payload that the layout above describes fully.
		return remaining.empty() ? buttons : std::vector<ButtonInfo>{};
	}

}
// namespace AqualinkAutomate::Messages
