#pragma once

#include "profiling/factories/profiler_factory.h"
#include "profiling/factories/profiling_unit_factory.h"
#include "profiling/formatters/profiling_formatters.h"
#include "profiling/profiling_units/domain.h"
#include "profiling/profiling_units/frame.h"
#include "profiling/profiling_units/zone.h"
#include "profiling/profiling_units/unit_colours.h"
#include "profiling/types/profiling_types.h"

namespace AqualinkAutomate::Profiling
{

	// CMake sets the value: true only in a debug build.
	inline constexpr bool TRACY_IS_ON_BY_DEFAULT{ AQUALINK_TRACY_IS_ON_BY_DEFAULT };

	void RegisterAvailableProfilers(Factory::ProfilerFactory& profiler, Factory::ProfilingUnitFactory& profiler_units);

	// Call this between two event handlers of the main loop.  A profiler that the user turned
	// off can only end when no handler uses it.
	void CompletePendingStop();

}
// namespace AqualinkAutomate::Profiling
