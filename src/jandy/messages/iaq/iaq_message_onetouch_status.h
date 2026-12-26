#pragma once

#include <cstdint>
#include <cstddef>
#include <string>
#include <span>
#include <vector>

#include "interfaces/imessagesignal_recv.h"
#include "messages/iaq/iaq_message.h"

namespace AqualinkAutomate::Messages
{

	// The state of the OneTouch buttons of the panel ("All OFF", "Spa Mode", "Clean Mode", and the
	// ones that the owner made). The payload is a count, that many button numbers, then the state, the
	// length of the name, and the name of each button.
	class IAQMessage_OneTouchStatus : public IAQMessage, public Interfaces::IMessageSignalRecv<IAQMessage_OneTouchStatus>
	{
	public:
		struct ButtonInfo
		{
			uint8_t id{ 0 };
			bool is_on{ false };
			std::string name;
		};

	public:
		IAQMessage_OneTouchStatus() noexcept;
		~IAQMessage_OneTouchStatus() override = default;
		const std::vector<uint8_t>& RawPayload() const;

		// Empty when the payload does not have the layout above.
		const std::vector<ButtonInfo>& Buttons() const;
		std::string ToString() const override;
		bool SerializeContents(std::vector<uint8_t>& message_bytes) const override;
		bool DeserializeContents(std::span<const uint8_t> message_bytes) override;

	private:
		static std::vector<ButtonInfo> ParseButtons(std::span<const uint8_t> payload);

	private:
		std::vector<uint8_t> m_RawPayload;
		std::vector<ButtonInfo> m_Buttons;
	};

}
// namespace AqualinkAutomate::Messages
