#include <format>

#include "messages/iaq/iaq_message_page_end.h"
#include "messages/jandy_message_ids.h"
#include "logging/logging.h"

using namespace AqualinkAutomate::Logging;

namespace AqualinkAutomate::Messages
{

	IAQMessage_PageEnd::IAQMessage_PageEnd() noexcept :
		IAQMessage(JandyMessageIds::IAQ_PageEnd),
		Interfaces::IMessageSignalRecv<IAQMessage_PageEnd>()
	{
	}


	const std::optional<std::chrono::local_time<std::chrono::minutes>>& IAQMessage_PageEnd::PanelTime() const
	{
		return m_PanelTime;
	}

	std::string IAQMessage_PageEnd::ToString() const
	{
		return std::format("Packet: {} || Payload: PanelTime: {}", IAQMessage::ToString(), m_PanelTime.has_value() ? std::format("{:%Y-%m-%d %H:%M}", m_PanelTime.value()) : "none");
	}

	bool IAQMessage_PageEnd::SerializeContents(std::vector<uint8_t>& message_bytes) const
	{
		return false;
	}

	bool IAQMessage_PageEnd::DeserializeContents(std::span<const uint8_t> message_bytes)
	{
		LogTrace(Channel::Messages, [&] { return std::format("Deserialising {} bytes from span into IAQMessage_PageEnd type", message_bytes.size()); });

		m_PanelTime.reset();
		if (message_bytes.size() <= Index_Minute + JandyMessage::PACKET_FOOTER_LENGTH)
		{
			return true;
		}

		constexpr int CENTURY{ 2000 };
		constexpr uint8_t HOURS_PER_DAY{ 24 };
		constexpr uint8_t MINUTES_PER_HOUR{ 60 };

		const std::chrono::year_month_day date{ std::chrono::year{ CENTURY + message_bytes[Index_Year] }, std::chrono::month{ message_bytes[Index_Month] }, std::chrono::day{ message_bytes[Index_Day] } };
		const uint8_t hour = message_bytes[Index_Hour];
		const uint8_t minute = message_bytes[Index_Minute];

		if (date.ok() && (hour < HOURS_PER_DAY) && (minute < MINUTES_PER_HOUR))
		{
			m_PanelTime = std::chrono::local_days{ date } + std::chrono::hours{ hour } + std::chrono::minutes{ minute };
		}

		return true;
	}

}
// namespace AqualinkAutomate::Messages
