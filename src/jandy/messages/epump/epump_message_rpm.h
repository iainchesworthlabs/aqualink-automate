#pragma once

#include <cstdint>
#include <cstddef>
#include <string>
#include <span>
#include <vector>

#include "interfaces/imessagesignal_recv.h"
#include "messages/epump/epump_message.h"

namespace AqualinkAutomate::Messages
{

	// EPUMP_RPM (0x44) goes from the panel to a pump and sets its speed. The pump repeats the value
	// in its reply (EPumpMessage_Status), so this message alone does not show that a pump exists.
	// The simulator (docs/alwin32/epump.md) and the logs of AqualinkD users agree on the layout.
	class EPumpMessage_RPM : public EPumpMessage, public Interfaces::IMessageSignalRecv<EPumpMessage_RPM>
	{
	public:
		static const uint8_t Index_RPM_Low = 5;
		static const uint8_t Index_RPM_High = 6;

	public:
		EPumpMessage_RPM() noexcept;
		~EPumpMessage_RPM() override = default;
		uint16_t RPM() const;
		std::string ToString() const override;
		bool SerializeContents(std::vector<uint8_t>& message_bytes) const override;
		bool DeserializeContents(std::span<const uint8_t> message_bytes) override;

	private:
		uint16_t m_RPM{ 0 };
	};

}
// namespace AqualinkAutomate::Messages
