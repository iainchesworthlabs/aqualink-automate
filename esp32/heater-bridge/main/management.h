#pragma once

#include <cstddef>
#include <span>
#include <string_view>

namespace HeaterBridge
{

	// Writes what the web page shows: the application, and facts about the board.
	std::size_t WriteFullState(std::span<char> buffer);

	// Commands for the board itself, and otherwise for the heating rules.
	const char* RunCommand(std::string_view text);

	// Saves settings, and confirms a new firmware after its first good minute. On the other core,
	// because a write to the flash is slow.
	void StartKeeper();

	void RestartSoon();

}
// namespace HeaterBridge
