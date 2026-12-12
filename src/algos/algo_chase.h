#pragma once
// algo_chase.h - algo_chase: pointer chase. Implementation: algo_chase.cpp.
#include <set>
#include <string>
#include <vector>
#include "algos/algo.h"

namespace ddr5 {

void algo_chase(Run& R, const Params& P);

struct ChaseOpts {
    std::vector<u64> mlp = {12};
    u64 seeds = 2; // seeds: chain layouts per mlp value (>= 1)
    static const std::set<std::string>& keys();
    static ChaseOpts from(const Params& P);
};

} // namespace ddr5
