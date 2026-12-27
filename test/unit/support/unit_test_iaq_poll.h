#pragma once

#include <cstdint>
#include <functional>
#include <span>

#include "messages/iaq/iaq_message_poll.h"
#include "messages/jandy_message_ids.h"

#include "support/unit_test_protocolmessagebuilder.h"

namespace AqualinkAutomate::Test
{

	// An emulated AqualinkTouch takes commands only after the panel polled it. This sends one poll to
	// its slots, also in a test without a replay harness.
	inline void SendIAQPoll(std::uint8_t address)
	{
		const auto frame = MessageBuilder::CreateValidChecksummedMessage(address, static_cast<std::uint8_t>(Messages::JandyMessageIds::IAQ_Poll), { 0x00 });

		Messages::IAQMessage_Poll poll;
		if (poll.Deserialize(std::as_bytes(std::span<const std::uint8_t>(frame))))
		{
			(*Messages::IAQMessage_Poll::GetSignal())(poll);
		}
	}

}
// namespace AqualinkAutomate::Test
