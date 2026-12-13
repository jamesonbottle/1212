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
    bool memLocked;  // the region was locked into RAM; false = the OS may have paged parts of it out
};

// The first line of the error log of a run. It says "memory NOT locked" when the region was not locked, so a log read
// later does not look like the record of a run that tested the RAM.
std::string run_header(u64 regionBytes, int threads, u64 runSeed, bool memLocked);

// What run_suite prints about errors; both only read the Run.
// What the failed test found: counts, where in the address space, which DQ lanes / beats
void print_failure_detail(const Run& R, u64 bad, u64 regionBytes);
void print_final_summary(const Run& R, const Cfg& cfg, const SuiteOutcome& o,
                         const std::vector<std::string>& failedNames);

} // namespace ddr5
