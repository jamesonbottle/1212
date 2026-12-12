#pragma once
// algo_march.h - algo_march: march tests (element parser and options). Implementation: algo_march.cpp.
#include <set>
#include <string>
#include <vector>
#include "algos/algo.h"

namespace ddr5 {

void algo_march(Run& R, const Params& P);

// march elements (algo_march.cpp)
struct MOp {
    char t;
    int v;
};
struct MEl {
    char dir;
    bool delay;
    u64 ms;
    bool dist = false;
    int dmode = 0;
    u64 dpasses = 1;
    std::vector<MOp> ops;
};
// "label=elements | label2=elements2"
struct MVar {
    std::string label;
    std::vector<MEl> els;
};
// `where` (Params::where(), e.g. "test 'x'
std::vector<MVar> parse_march_variants(const std::string& str, const Logger& log, const std::string& where = "");

struct MarchOpts {
    std::vector<MVar> variants;
    std::vector<std::pair<std::string, OrderSpec>> orders;
    std::vector<u64> strides; // stride, in lines; {1} unless an order is a stride order
    std::vector<u64> bursts;  // burst: lines per element step; never empty
    bool anyDist = false;     // some element is a disturb element X(...)
    int width = 32;
    bool nt = false, flush = true;
    static const std::set<std::string>& keys();
    static MarchOpts from(const Params& P, const Logger& log);
};

} // namespace ddr5
