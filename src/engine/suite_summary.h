#pragma once
// suite_summary.h - what run_suite prints about errors: the failure detail of one test and the final summary.
#include <string>
#include <vector>
#include "engine/params.h"
#include "engine/run.h"

namespace ddr5 {

// Bytes as GiB for printing; a region never nears 2^53 bytes, so the double is exact.
inline double gib(u64 bytes) {
    return (double)bytes / 1073741824.0;
}

// What run_suite knows when the run ends.
struct SuiteOutcome {
    double elapsed;  // seconds since the first test started
    bool incomplete; // stopped by a request nobody made in advance (Ctrl-C, the GUI's Stop)
    u64 regionBytes; // bytes tested in all
    u64 runSeed;
    int failedTests; // failing test runs, counting repeats over loops
};

// What run_suite prints about errors. A friend of Run: it reads the statistics and the progress.
struct SuiteSummary {
    // What the failed test found: counts, where in the address space, which DQ lanes / beats
    static void print_failure_detail(Run& R, u64 bad, u64 regionBytes);
    static void print_final_summary(Run& R, const Cfg& cfg, const SuiteOutcome& o,
                                    const std::vector<std::string>& failedNames);
};

} // namespace ddr5
