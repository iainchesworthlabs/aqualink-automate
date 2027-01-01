#pragma once

namespace AqualinkAutomate::Platform
{

	// Gives an environment variable of this process a value, unless it has one already.
	// Call it only while the process has one thread.
	void SetEnvVariableIfAbsent(const char* name, const char* value);

}
// namespace AqualinkAutomate::Platform
