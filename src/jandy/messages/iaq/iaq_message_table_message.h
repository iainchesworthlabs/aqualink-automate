#pragma once

#include <cstddef>
#include <string>
#include <span>
#include <vector>

#include "interfaces/imessagesignal_recv.h"
#include "messages/iaq/iaq_message.h"

namespace AqualinkAutomate::Messages
{

	// IAQ_TableMessage (0x26) has TWO bytes before the text: the group and the row. PageMessage
	// (0x25) has only the row. Group 0 is the main list of the page. Group 1 is the list of
	// devices or functions beside it, on the pages that have one. Recordings of the Help,
	// Schedule and Spa Remotes pages of a real panel confirm this.
	class IAQMessage_TableMessage : public IAQMessage, public Interfaces::IMessageSignalRecv<IAQMessage_TableMessage>
	{
	public:
		static constexpr uint8_t Index_Group = 4;
		static constexpr uint8_t Index_Row = 5;
		static constexpr uint8_t Index_LineText = 6;

	public:
		IAQMessage_TableMessage() noexcept;
		~IAQMessage_TableMessage() override = default;
		uint8_t Group() const;
		uint8_t Row() const;
		std::string Line() const;
		std::string ToString() const override;
		bool SerializeContents(std::vector<uint8_t>& message_bytes) const override;
		bool DeserializeContents(std::span<const uint8_t> message_bytes) override;

	private:
		uint8_t m_Group{ 0 };
		uint8_t m_Row{ 0 };
		std::string m_Line;
	};

}
// namespace AqualinkAutomate::Messages
