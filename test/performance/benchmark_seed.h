#pragma once

#include <random>

namespace AqualinkAutomate::Performance
{

	// Every benchmark payload comes from this fixed seed, so that two builds are
	// timed on identical data and a difference between them is a difference in code.
	inline constexpr std::mt19937::result_type BENCHMARK_SEED{ 20261224U };

}
// namespace AqualinkAutomate::Performance
