#pragma once

#include <cstdint>
#include <cstddef>
#include <string>
#include <span>
#include <vector>

#include "interfaces/imessagesignal_recv.h"
#include "messages/light/light_message.h"

namespace AqualinkAutomate::Messages
{

	enum class LightStates : uint8_t
	{
		Off,
		On,
		Unknown
	};

	// The status of a Jandy Infinite WaterColors light controller (addresses 0xF0 to 0xF4). It is the
	// reply to a poll (0x30), so its destination is the controller.
	//
	// The layout comes from one set of logs of the AqualinkD project. In these, byte [38] is the
	// brightness in percent. Bit 7 of byte [45] was set while the light was on, and clear after the
	// panel switched it off. The bytes with the colour are not known.
	class LightMessage_Status : public LightMessage, public Interfaces::IMessageSignalRecv<LightMessage_Status>
	{
	public:
		// The same command, sent to an iAqualink, is IAQ_ControlReady.
		static constexpr JandyMessageIds REPLY_ID{ JandyMessageIds::IAQ_ControlReady };

		static constexpr uint8_t Index_Brightness{ 38 };
		static constexpr uint8_t Index_State{ 45 };
		static constexpr uint8_t STATE_ON{ 0x80 };

	public:
		LightMessage_Status() noexcept;
		~LightMessage_Status() override = default;

		LightStates State() const;
		bool IsOn() const;

		// In percent. The light also reports it while it is off.
		uint8_t Brightness() const;

		std::string ToString() const override;

		bool SerializeContents(std::vector<uint8_t>& message_bytes) const override;
		bool DeserializeContents(std::span<const uint8_t> message_bytes) override;

	private:
		LightStates m_State{ LightStates::Unknown };
		uint8_t m_Brightness{ 0 };
	};

}
// namespace AqualinkAutomate::Messages
