#include <cstdlib>

#include "platform/environment.h"

namespace AqualinkAutomate::Platform
{

	void SetEnvVariableIfAbsent(const char* name, const char* value)
	{
		setenv(name, value, /*overwrite=*/0);
	}

}
// namespace AqualinkAutomate::Platform
