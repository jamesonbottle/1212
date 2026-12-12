#pragma once
// algo_rwstorm.h - algo_rwstorm: concurrent rewrite and verify. Implementation: algo_rwstorm.cpp.
#include <set>
#include <string>
#include <vector>
#include "algos/algo.h"

namespace ddr5 {

void algo_rwstorm(Run& R, const Params& P);

struct RwstormOpts : IoOpts { // order = the writer's (random), verify_order = the reader's (seq)
    u64 passes = 4;           // passes of rewrite / concurrent verify (>= 1)
    static const std::set<std::string>& keys();
    static RwstormOpts from(const Params& P, const Logger& log);
};

} // namespace ddr5
