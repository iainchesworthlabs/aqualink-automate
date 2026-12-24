#include <benchmark/benchmark.h>

#include "benchmark_failure.h"
#include "jandy/protocol/jandy_protocol_registration.h"
#include "logging/logging.h"
#include "logging/logging_initialise.h"
#include "logging/logging_severity_filter.h"
#include "pentair/protocol/pentair_protocol_registration.h"

using namespace AqualinkAutomate;

int main(int argc, char** argv) 
{
    // Turn off all logging barring FATAL messages to help not skew performance tests
    // by writting logging messages to the console.

    Logging::SeverityFiltering::SetGlobalFilterLevel(Logging::Severity::Fatal);
    Logging::Initialise();

    // Register the generators as the application does. Without them the registry
    // rejects every buffer, and the message loop benchmarks time an early return.
    Jandy::Protocol::RegisterMessageGenerator();
    Pentair::Protocol::RegisterMessageGenerator();
    
    benchmark::Initialize(&argc, argv);
    
    if (benchmark::ReportUnrecognizedArguments(argc, argv))
    {
        return 1;
    }
 
    benchmark::RunSpecifiedBenchmarks();

    return Performance::g_BenchmarkFailed ? 1 : 0;
}
