#pragma once

#include <mutex>

#include "tcp.h"
#include "virtual_board.h"

namespace HeaterBridge
{

	// The web server of the board, for a PC: the same page and the same addresses. Never returns.
	void RunWebServer(TcpListener& listener, VirtualBoard& board, std::mutex& lock);

	uint64_t NowMs();

}
// namespace HeaterBridge
