#pragma once

#include <cstdint>
#include <string>
#include <span>
#include <vector>

#include "interfaces/imessagesignal_recv.h"
#include "messages/epump/epump_message.h"

namespace AqualinkAutomate::Messages
{

	// EPUMP_Stop (0x42) goes from the panel to a pump. While the pump must be off, the panel sends
	// it in place of the speed (EPumpMessage_RPM). The reply is an empty acknowledgement.
	class EPumpMessage_Stop : public EPumpMessage, public Interfaces::IMessageSignalRecv<EPumpMessage_Stop>
	{
	public:
		EPumpMessage_Stop() noexcept;
		~EPumpMessage_Stop() override = default;
		std::string ToString() const override;
		bool SerializeContents(std::vector<uint8_t>& message_bytes) const override;
		bool DeserializeContents(std::span<const uint8_t> message_bytes) override;
	};

}
// namespace AqualinkAutomate::Messages
