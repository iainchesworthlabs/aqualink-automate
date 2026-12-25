#pragma once

#include <cstdint>

namespace AqualinkAutomate::Devices::Capabilities
{

	// What an emulated device can send at this time. See Equipment::LateReplyGuard.
	enum class ReplyLimit : std::uint8_t
	{
		None,      // Everything.
		EmptyOnly, // Replies with no key, query or command: a late one operates nothing.
		Silent     // Nothing.
	};

}
// namespace AqualinkAutomate::Devices::Capabilities
