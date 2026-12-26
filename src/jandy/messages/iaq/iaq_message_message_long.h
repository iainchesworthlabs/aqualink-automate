#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <span>
#include <vector>

#include "interfaces/imessagesignal_recv.h"
#include "messages/iaq/iaq_message.h"

namespace AqualinkAutomate::Messages
{

	// A pop-up message of the panel (examples: "Please wait...", "Invalid Pump Speed"). The payload is
	// two bytes that are not decoded, the text, and the texts of the buttons. Each text ends with 0x00.
	class IAQMessage_MessageLong : public IAQMessage, public Interfaces::IMessageSignalRecv<IAQMessage_MessageLong>
	{
	public:
		IAQMessage_MessageLong() noexcept;
		~IAQMessage_MessageLong() override = default;

		// The text on one line. Empty when the panel removes the pop-up message.
		const std::string& Text() const;
		const std::vector<std::string>& Buttons() const;

		std::string ToString() const override;
		bool SerializeContents(std::vector<uint8_t>& message_bytes) const override;
		bool DeserializeContents(std::span<const uint8_t> message_bytes) override;

	private:
		std::string m_Text;
		std::vector<std::string> m_Buttons;
	};

}
// namespace AqualinkAutomate::Messages
