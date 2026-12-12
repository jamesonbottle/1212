#pragma once
// algo_hammer.h - algo_hammer: row hammer. Implementation: algo_hammer.cpp.
#include <set>
#include <string>
#include <vector>
#include "algos/algo.h"

namespace ddr5 {

void algo_hammer(Run& R, const Params& P);

struct HammerOpts {
    std::vector<u64> rowstride;
    std::vector<u64> aggressors; // aggressor rows per round (n-sided)
    u64 acts = 400000;           // activations per aggressor per round
    u64 rounds = 24;             // rounds per job
    static const std::set<std::string>& keys();
    static HammerOpts from(const Params& P);
};

} // namespace ddr5
