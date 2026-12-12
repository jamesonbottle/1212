#pragma once
// algo_probe.h - algo_probe: stride probe. Implementation: algo_probe.cpp.
#include <set>
#include <string>
#include <vector>
#include "algos/algo.h"

namespace ddr5 {

void algo_probe(Run& R, const Params& P);

struct ProbeOpts {
    std::vector<u64> stride;
    u64 samples = 20000; // samples per stride (>= 1000)
    static const std::set<std::string>& keys();
    static ProbeOpts from(const Params& P);
};

} // namespace ddr5
