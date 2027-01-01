#include <format>

#include "messages/epump/epump_message_status.h"
#include "messages/jandy_message_ids.h"
#include "messages/jandy_message_text_helpers.h"
#include "logging/logging.h"

using namespace AqualinkAutomate::Logging;

namespace AqualinkAutomate::Messages
{

	EPumpMessage_Status::EPumpMessage_Status() noexcept :
		EPumpMessage(JandyMessageIds::EPUMP_Status),
		Interfaces::IMessageSignalRecv<EPumpMessage_Status>()
	{
	}


	uint8_t EPumpMessage_Status::SubCommand() const
	{
		return m_SubCommand;
	}

	const std::optional<uint16_t>& EPumpMessage_Status::RPM() const
	{
		return m_RPM;
	}

	const std::optional<uint16_t>& EPumpMessage_Status::Watts() const
	{
		return m_Watts;
	}

	std::string EPumpMessage_Status::ToString() const
	{
		return std::format("Packet: {} || Payload: SubCommand: 0x{:02x}, RPM: {}, Watts: {}", EPumpMessage::ToString(), m_SubCommand, m_RPM.has_value() ? std::format("{}", m_RPM.value()) : "none", m_Watts.has_value() ? std::format("{}", m_Watts.value()) : "none");
	}

	bool EPumpMessage_Status::SerializeContents(std::vector<uint8_t>& message_bytes) const
	{
		message_bytes.emplace_back(m_SubCommand);

		return true;
	}

	bool EPumpMessage_Status::DeserializeContents(std::span<const uint8_t> message_bytes)
	{
		LogTrace(Channel::Messages, [&] { return std::format("Deserialising {} bytes from span into EPumpMessage_Status type", message_bytes.size()); });

		m_RPM.reset();
		m_Watts.reset();

		if (!Text::RequireIndex(message_bytes, Index_SubCommand, "EPumpMessage_Status", "SubCommand"))
		{
			return false;
		}

		constexpr uint16_t RPM_SCALE{ 4 };

		// Reads a 16-bit value, unless it would overlap the footer.
		const auto read_value = [&message_bytes](std::size_t low_index) -> std::optional<uint16_t>
			{
				if (message_bytes.size() <= low_index + 1 + JandyMessage::PACKET_FOOTER_LENGTH)
				{
					return std::nullopt;
				}

				return Text::ReadU16LE(message_bytes, low_index);
			};

		const auto to_rpm = [](std::optional<uint16_t> value)
			{
				return value.transform([](uint16_t quarters) { return static_cast<uint16_t>(quarters / RPM_SCALE); });
			};

		m_SubCommand = Text::ReadU8(message_bytes, Index_SubCommand);
		if (SUBCOMMAND_SPEED == m_SubCommand)
		{
			m_RPM = to_rpm(read_value(Index_Speed));
		}
		else if (const auto value = read_value(Index_Value); (SUBCOMMAND_VALUE == m_SubCommand) && value.has_value())
		{
			const uint8_t selector = Text::ReadU8(message_bytes, Index_Selector);
			if (SELECTOR_WATTS == selector)
			{
				m_Watts = value;
			}
			else if (SELECTOR_SPEED == selector)
			{
				m_RPM = to_rpm(value);
			}
		}

		return true;
	}

}
// namespace AqualinkAutomate::Messages
