#include <windows.h>

#include "platform/environment.h"

namespace AqualinkAutomate::Platform
{

	void SetEnvVariableIfAbsent(const char* name, const char* value)
	{
		if (GetEnvironmentVariableA(name, nullptr, 0) == 0)
		{
			SetEnvironmentVariableA(name, value);
		}
	}

}
// namespace AqualinkAutomate::Platform
