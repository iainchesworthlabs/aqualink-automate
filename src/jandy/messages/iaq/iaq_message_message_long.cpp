#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <format>

#include "messages/iaq/iaq_message_message_long.h"
#include "messages/jandy_message_ids.h"
#include "messages/jandy_message_text_helpers.h"
#include "logging/logging.h"

using namespace AqualinkAutomate::Logging;

namespace AqualinkAutomate::Messages
{

	namespace
	{
		constexpr std::size_t INDEX_TEXT{ 6 };
		constexpr uint8_t TEXT_END{ 0x00 };
		constexpr uint8_t LINE_BREAK{ 0x0a };
	}
	// anonymous namespace

	IAQMessage_MessageLong::IAQMessage_MessageLong() noexcept :
		IAQMessage(JandyMessageIds::IAQ_MessageLong),
		Interfaces::IMessageSignalRecv<IAQMessage_MessageLong>()
	{
	}


	const std::string& IAQMessage_MessageLong::Text() const
	{
		return m_Text;
	}

	const std::vector<std::string>& IAQMessage_MessageLong::Buttons() const
	{
		return m_Buttons;
	}

	std::string IAQMessage_MessageLong::ToString() const
	{
		return std::format("Packet: {} || Text: '{}', Buttons: {}", IAQMessage::ToString(), m_Text, m_Buttons.size());
	}

	bool IAQMessage_MessageLong::SerializeContents(std::vector<uint8_t>& message_bytes) const
	{
		return false;
	}

	bool IAQMessage_MessageLong::DeserializeContents(std::span<const uint8_t> message_bytes)
	{
		LogTrace(Channel::Messages, [&] { return std::format("Deserialising {} bytes from span into IAQMessage_MessageLong type", message_bytes.size()); });

		m_Text.clear();
		m_Buttons.clear();

		if (message_bytes.size() <= INDEX_TEXT + JandyMessage::PACKET_FOOTER_LENGTH)
		{
			return true;
		}

		auto remaining = message_bytes.subspan(INDEX_TEXT, message_bytes.size() - INDEX_TEXT - JandyMessage::PACKET_FOOTER_LENGTH);
		for (bool is_message = true; !remaining.empty(); is_message = false)
		{
			const auto length = static_cast<std::size_t>(std::ranges::find(remaining, TEXT_END) - remaining.begin());

			std::vector<uint8_t> line(remaining.begin(), remaining.begin() + static_cast<std::ptrdiff_t>(length));
			std::ranges::replace(line, LINE_BREAK, static_cast<uint8_t>(' '));

			std::string text;
			Text::AppendSanitisedAscii(text, line);

			if (is_message)
			{
				m_Text = std::move(text);
			}
			else if (!text.empty())
			{
				m_Buttons.push_back(std::move(text));
			}

			remaining = remaining.subspan(std::min(length + 1, remaining.size()));
		}

		return true;
	}

}
// namespace AqualinkAutomate::Messages
