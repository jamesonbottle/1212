#pragma once
// algo_fill.h - algo_fill: solid, checker and pattern fill with verify. Implementation: algo_fill.cpp.
#include <set>
#include <string>
#include <vector>
#include "algos/algo.h"

namespace ddr5 {

void algo_fill(Run& R, const Params& P);

struct FillOpts : IoOpts {
    bool both = false;         // run every data variant normal and inverted
    bool cross = false;        // verify the window of the next thread
    u64 reads = 1;             // verify passes per job (>= 1)
    std::vector<u64> dwell_ms; // idle time between write and verify; never empty
    std::vector<int> disturb;  // disturb modes (parse_dmode); {-1} = none
    u64 disturb_passes = 2;    // passes of disturb traffic (>= 1)
    static const std::set<std::string>& keys();
    static FillOpts from(const Params& P, const Logger& log);
};

} // namespace ddr5
