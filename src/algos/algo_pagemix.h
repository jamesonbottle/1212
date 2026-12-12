#pragma once
// algo_pagemix.h - algo_pagemix: page shuffle. Implementation: algo_pagemix.cpp.
#include <set>
#include <string>
#include <vector>
#include "algos/algo.h"

namespace ddr5 {

void algo_pagemix(Run& R, const Params& P);

struct PagemixOpts {
    double seconds = 30;
    static const std::set<std::string>& keys();
    static PagemixOpts from(const Params& P);
};

} // namespace ddr5
