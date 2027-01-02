#pragma once

#include <cstddef>
#include <span>
#include <string_view>

#include "bridge_app.h"

namespace HeaterBridge
{

	// Runs the heating rules each 100 ms. This task alone owns the application: the other tasks send
	// it requests, and read a copy that it makes after each round. So they can never hold it up.
	void StartControl(const StoredSettings& settings);

	// The last copy, for the tasks of the other core. They may keep it for as long as they need.
	class AppCopy
	{
	public:
		AppCopy();
		~AppCopy();
		AppCopy(const AppCopy&) = delete;
		AppCopy& operator=(const AppCopy&) = delete;

		const BridgeApp* operator->() const;
	};

	// Sends a command to the rules, and returns "ok" or the reason why it was refused.
	const char* AskControl(std::string_view command);

	void GiveBenchReply(const JandyFrame& frame);

	// Waits for settings that must go to the flash. False: nothing came within a second.
	bool WaitForSettings(StoredSettings& settings);

}
// namespace HeaterBridge
