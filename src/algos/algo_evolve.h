#pragma once
// algo_evolve.h - algo_evolve: evolving data (per-line generation helpers and options). Implementation:
// algo_evolve.cpp.
#include <set>
#include <string>
#include <vector>
#include "algos/algo.h"

namespace ddr5 {

void algo_evolve(Run& R, const Params& P);

// algo: evolve (data that changes from pass to pass)
inline u64 mulhi64(u64 a, u64 b) {
#if defined(_MSC_VER)
    return __umulh(a, b);
#else
    return (u64)(((unsigned __int128)a * b) >> 64);
#endif
}
// The period of a line, uniform in 1..maxp.
inline u64 evo_period(u64 g, u64 seed, u64 maxp) {
    return 1 + mulhi64(splitmix(g ^ seed), maxp);
}
// The part of a line's data that depends only on its generation; evo_make_k adds the line.
inline u64 evo_key(u64 seed, u64 gen) {
    return splitmix(seed ^ (gen * 0xD6E8FEB86659FD93ull));
}
inline void evo_make_k(u64 g, u64 k, Rng rng, Line& o) { // rng: Run::rng
    for (u64 j = 0; j < 8; j++)
        o.w[j] = mix64(k + (g << 3) + j, rng); // follows the selected RNG (Advanced > RNG / --rng)
}
inline void evo_make(u64 g, u64 gen, u64 seed, Rng rng, Line& o) {
    evo_make_k(g, evo_key(seed, gen), rng, o);
}
// What a pass needs per line, as a table indexed by the line's period.
struct EvoPass {
    static constexpr u64 kMax = 1024;
    u64 seed = 0, maxp = 1, p = 0;
    std::vector<u64> k;  // k[per] = evo_key(seed, p / per)
    std::vector<u8> due; // due[per] = (p % per == 0)
    bool tab = false;
    void init(u64 seed_, u64 maxp_) {
        seed = seed_;
        maxp = maxp_;
        tab = maxp <= kMax;
        if (tab) {
            k.assign(maxp + 1, 0);
            due.assign(maxp + 1, 0);
        }
    }
    void set(u64 pass) {
        p = pass;
        if (!tab)
            return;
        for (u64 per = 1; per <= maxp; per++) {
            k[per] = evo_key(seed, p / per);
            due[per] = p % per == 0;
        }
    }
    bool is_due(u64 per) const { return tab ? due[per] != 0 : p % per == 0; }
    u64 key(u64 per) const { return tab ? k[per] : evo_key(seed, p / per); }
};

struct EvolveOpts : IoOpts { // order = generation writes (random), verify_order = default seq
    bool cross = false;      // verify the window of the next thread
    u64 passes = 16;         // passes (>= 1)
    u64 period = 8;          // longest update period of a line, in passes (>= 1)
    static const std::set<std::string>& keys();
    static EvolveOpts from(const Params& P, const Logger& log);
};

} // namespace ddr5
