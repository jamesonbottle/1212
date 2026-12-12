#pragma once
// algo.h - what the ten algo_*.cpp files share (OrderSpec, helpers, IoOpts) plus the registry.
// Each algorithm has its own header, algo_<name>.h, with its entry point, options struct and private helpers.
#include <map>
#include <set>
#include <string>
#include <vector>
#include "engine/order.h"
#include "engine/params.h"
#include "engine/run.h"
#include "engine/seed.h"
#include "engine/types.h"

namespace ddr5 {

using AlgoFn = void (*)(Run&, const Params&);

const std::map<std::string, AlgoFn>& algos();
// The test keys (src/engine/suite_data.cpp) an algo understands (empty for an unknown algo name)
const std::set<std::string>& algo_keys(const std::string& algo);
std::vector<std::string> unknown_keys(const TestDef& t);
// Problems with the VALUES of a test (not a number, not a flag, unknown order
std::vector<std::string> bad_values(const TestDef& t);

// shared helpers (algo.cpp)
struct OrderSpec {
    Order::K k = Order::SEQ;
    bool rev = false;
};
OrderSpec ospec(const Params& P, const char* key, const char* def, const Logger& log);
std::vector<u64> stride_list(const Params& P, bool needed);
void disturb_traffic(Run& R, const View& d, int mode, u64 passes, u64 seed);
int parse_dmode(const std::string& s);
bool disturb_possible(Run& R, u64 wl, const char* what);

// typed test options One struct per algo, parsed ONCE before R.parallel: the algo body reads fields
// What fill, rwstorm and evolve share: write/verify order, strides, bus width, non-temporal stores, flush.
struct IoOpts {
    OrderSpec write, verify;  // order, verify_order (vdef = null: defaults to order)
    bool strided = false;     // either order is a stride order
    std::vector<u64> strides; // stride, in lines; {1} when not strided
    int width = 32;           // bus width of the accesses in bits
    bool nt = false;          // non-temporal stores
    bool flush = true;        // clflush after access
    void read(const Params& P, const Logger& log, const char* wdef, const char* vdef = nullptr);
};

} // namespace ddr5
