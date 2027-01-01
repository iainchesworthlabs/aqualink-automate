#pragma once

namespace HeaterBridge
{

	// Starts the real-time loop: it reads the RS-485 link and answers as a JXi within a fixed time,
	// or not at all.
	void StartBusLoop();

}
// namespace HeaterBridge
