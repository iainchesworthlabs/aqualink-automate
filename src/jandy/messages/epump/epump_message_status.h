#pragma once

#include <cstdint>
#include <cstddef>
#include <optional>
#include <string>
#include <span>
#include <vector>

#include "interfaces/imessagesignal_recv.h"
#include "messages/epump/epump_message.h"

namespace AqualinkAutomate::Messages
{

	// EPUMP_Status (0x1F) is the reply of a pump. It goes to the panel and does not say which pump
	// sent it. The subcommand is the command that it answers, and tells what the value is:
	//
	//   00 1f 44 00 <low> <high> 00       speed: RPM x 4
	//   00 1f 45 00 05 <low> <high>       power: watts
	//   00 1f 45 00 00 <low> <high>       speed: RPM x 4 (only seen in the simulator)
	//
	// The first two come from the logs of AqualinkD users, which agree with the values that their
	// panels showed. There is no recording of our own.
	class EPumpMessage_Status : public EPumpMessage, public Interfaces::IMessageSignalRecv<EPumpMessage_Status>
	{
	public:
		static const uint8_t Index_SubCommand = 4;
		static const uint8_t Index_Speed = 6;
		static const uint8_t Index_Selector = 6;
		static const uint8_t Index_Value = 7;

		static const uint8_t SUBCOMMAND_SPEED = 0x44;
		static const uint8_t SUBCOMMAND_VALUE = 0x45;
		static const uint8_t SELECTOR_SPEED = 0x00;
		static const uint8_t SELECTOR_WATTS = 0x05;

	public:
		EPumpMessage_Status() noexcept;
		~EPumpMessage_Status() override = default;
		uint8_t SubCommand() const;

		// Empty when the reply does not have this value.
		const std::optional<uint16_t>& RPM() const;
		const std::optional<uint16_t>& Watts() const;

		std::string ToString() const override;
		bool SerializeContents(std::vector<uint8_t>& message_bytes) const override;
		bool DeserializeContents(std::span<const uint8_t> message_bytes) override;

	private:
		uint8_t m_SubCommand{ 0 };
		std::optional<uint16_t> m_RPM;
		std::optional<uint16_t> m_Watts;
	};

}
// namespace AqualinkAutomate::Messages
