#pragma once

#include <memory>

#include "interfaces/iprofiler.h"
#include "interfaces/iprofilingunit.h"

namespace AqualinkAutomate::Types
{

	using ProfilerTypePtr = std::shared_ptr<Interfaces::IProfiler>;
	// Does not delete the shared unit that has no effect (see ProfilingUnitFactory).
	struct ProfilingUnitDeleter
	{
		ProfilingUnitDeleter() = default;

		template<typename UNIT>
		ProfilingUnitDeleter(const std::default_delete<UNIT>&) noexcept
		{
		}

		void operator()(Interfaces::IProfilingUnit* unit) const noexcept;
	};

	using ProfilingUnitTypePtr = std::unique_ptr<Interfaces::IProfilingUnit, ProfilingUnitDeleter>;

	enum class ProfilerTypes
	{
		Tracy,
		UProf,
		VTune
	};

}
// namespace AqualinkAutomate::Types
