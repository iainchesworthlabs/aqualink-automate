#pragma once

#include <benchmark/benchmark.h>

namespace AqualinkAutomate::Performance
{

	// Google Benchmark exits with 0 even when a benchmark calls SkipWithError().
	// This flag lets main() turn such an error into a failed smoke test.
	inline bool g_BenchmarkFailed{ false };

	// Stop a benchmark that is not doing the work it claims to time.
	inline void FailBenchmark(benchmark::State& state, const char* reason)
	{
		g_BenchmarkFailed = true;
		state.SkipWithError(reason);
	}

}
// namespace AqualinkAutomate::Performance
