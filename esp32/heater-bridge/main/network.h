#pragma once

#include <array>
#include <string_view>

namespace HeaterBridge::Network
{

	struct StatusText
	{
		const char* mode{ "off" };	// "setup": own network of the board. "joined": on the home network.
		std::array<char, 16> address{};
	};

	// Joins the stored network, or opens the setup network when there is none.
	void Start();
	StatusText Status();

	// "name<TAB>password". Stores it and joins.
	const char* Join(std::string_view login);

}
// namespace HeaterBridge::Network
