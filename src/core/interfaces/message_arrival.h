#pragma once

#include <chrono>

namespace AqualinkAutomate::Interfaces
{

	// When the bytes of a message reached the app. A link that holds data back shows here as a
	// silence that the bus did not have.
	struct MessageArrival
	{
		std::chrono::steady_clock::time_point last_byte{};

		// Between the message before it and its first byte. Zero for the first message.
		std::chrono::steady_clock::duration silence_before{};

		// The longest wait between two of its own bytes.
		std::chrono::steady_clock::duration longest_gap{};
	};

}
// namespace AqualinkAutomate::Interfaces
