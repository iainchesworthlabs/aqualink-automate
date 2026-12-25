#pragma once

#include <cstdint>
#include <cstddef>
#include <optional>
#include <string>
#include <span>
#include <vector>

#include "interfaces/imessagesignal_recv.h"
#include "messages/chemlink/chemlink_message.h"

namespace AqualinkAutomate::Messages
{

	// Chemlink_Response (0x21) is the reply of a ChemLink. It goes to the panel and does not say
	// which ChemLink sent it. The first byte is the command that it answers. The reply to command
	// 0x02 has the two readings:
	//
	//   00 21 02 <ORP / 10> 00 <pH x 10> 00
	//
	// The simulator (docs/alwin32/aquatemp-wtrmatic.md) and one frame from a log of an AqualinkD
	// user agree on this. There is no recording of our own.
	class ChemlinkMessage_Response : public ChemlinkMessage, public Interfaces::IMessageSignalRecv<ChemlinkMessage_Response>
	{
	public:
		static const uint8_t Index_Command = 4;
		static const uint8_t Index_ORP = 5;
		static const uint8_t Index_pH = 7;

		static const uint8_t COMMAND_READINGS = 0x02;

	public:
		ChemlinkMessage_Response() noexcept;
		~ChemlinkMessage_Response() override = default;

		uint8_t Command() const;

		// Empty when the reply has no readings.
		const std::optional<uint16_t>& ORPMillivolts() const;
		const std::optional<float>& pH() const;

		std::string ToString() const override;
		bool SerializeContents(std::vector<uint8_t>& message_bytes) const override;
		bool DeserializeContents(std::span<const uint8_t> message_bytes) override;

	private:
		uint8_t m_Command{ 0 };
		std::optional<uint16_t> m_ORPMillivolts;
		std::optional<float> m_pH;
	};

}
// namespace AqualinkAutomate::Messages
