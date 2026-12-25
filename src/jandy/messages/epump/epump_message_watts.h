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

	// EPUMP_Watts (0x45) goes from the panel to a pump and asks for one value. The selector tells
	// which: 5 is the power in watts. The value is in the reply (EPumpMessage_Status).
	class EPumpMessage_Watts : public EPumpMessage, public Interfaces::IMessageSignalRecv<EPumpMessage_Watts>
	{
	public:
		static const uint8_t Index_Selector = 5;

	public:
		EPumpMessage_Watts() noexcept;
		~EPumpMessage_Watts() override = default;
		uint8_t Selector() const;
		std::string ToString() const override;
		bool SerializeContents(std::vector<uint8_t>& message_bytes) const override;
		bool DeserializeContents(std::span<const uint8_t> message_bytes) override;

	private:
		uint8_t m_Selector{ 0 };
	};

}
// namespace AqualinkAutomate::Messages
