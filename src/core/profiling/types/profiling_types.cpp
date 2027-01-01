#include "profiling/types/profiling_types.h"

namespace AqualinkAutomate::Types
{

	void ProfilingUnitDeleter::operator()(Interfaces::IProfilingUnit* unit) const noexcept
	{
		if (!unit->IsShared())
		{
			delete unit;
		}
	}

}
// namespace AqualinkAutomate::Types
