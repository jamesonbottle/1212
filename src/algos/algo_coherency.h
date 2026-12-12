#pragma once
// algo_coherency.h - algo_coherency: cache coherency. Implementation: algo_coherency.cpp.
#include <set>
#include <string>
#include <vector>
#include "algos/algo.h"

namespace ddr5 {

void algo_coherency(Run& R, const Params& P);

struct CoherencyOpts {
    std::vector<u64> lines = {2, 8, 64};
    u64 inc = 1000;     // inc: increments per thread per round (>= 1)
    double seconds = 8; // seconds per `lines` value
    static const std::set<std::string>& keys();
    static CoherencyOpts from(const Params& P);
};

} // namespace ddr5
