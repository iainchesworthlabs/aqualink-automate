#pragma once

namespace HeaterBridge
{

	// Starts the bench panel: a second UART that asks as the panel does, over the same two pins, and
	// measures the gap that a real panel would see.
	void StartBenchPanel();

}
// namespace HeaterBridge
