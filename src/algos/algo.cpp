// algo.cpp - shared algo helpers and the algo registry (algos()).
#include "algos/algo.h"
#include "algos/algo_fill.h"
#include "algos/algo_march.h"
#include "algos/algo_hammer.h"
#include "algos/algo_copy.h"
#include "algos/algo_chase.h"
#include "algos/algo_rwstorm.h"
#include "algos/algo_evolve.h"
#include "algos/algo_probe.h"
#include "algos/algo_pagemix.h"
#include "algos/algo_coherency.h"
#include <atomic>
#include "engine/gen.h"
#include "engine/lineio.h"
#include "engine/run_loops.h"

namespace ddr5 {

OrderSpec ospec(const Params& P, const char* key, const char* def, const Logger& log) {
    OrderSpec s;
    if (!Order::parse(P.str(key, def), s.k, s.rev)) {
        log.emitf("%skey '%s': unknown address order '%s'\n", P.where().c_str(), key, P.str(key, def).c_str());
    }
    return s;
}
std::vector<u64> stride_list(const Params& P, bool needed) {
    std::vector<u64> o;
    if (!needed) {
        o.push_back(1);
        return o;
    }
    for (u64 b : P.nums("stride", "4K")) {
        o.push_back(std::max<u64>(1, b / kLineBytes));
    }
    return o;
}

void IoOpts::read(const Params& P, const Logger& log, const char* wdef, const char* vdef) {
    const std::string vd = vdef ? vdef : P.str("order", wdef);
    write = ospec(P, "order", wdef, log);
    verify = ospec(P, "verify_order", vd.c_str(), log);
    strided = write.k == Order::STRIDE || verify.k == Order::STRIDE;
    strides = stride_list(P, strided);
    width = (int)P.num("width", 32);
    nt = P.flag("nt", false);
    flush = P.flag("flush", true);
}

// disturb traffic (manufacturer-style "disturb between write and read")
static std::atomic<u64> g_sink{0};
void disturb_traffic(Run& R, const View& d, int mode, u64 passes, u64 seed) {
    Order o;
    o.init(Order::RANDOM, d.n, 1, seed, R.salt);
    u64 acc = 0;
    for (u64 p = 0; p < passes && !R.stop; p++)
        walk(R, o, false, [&](u64 i) {
            u8* a = d.base + i * kLineBytes;
            if (mode != 1) {
                Line t;
                IO<32, 0, 0>::load(a, t);
                flush_line(a);
                acc ^= t.w[0];
            }
            if (mode >= 1) {
                Line l;
                for (u64 k = 0; k < 8; k++)
                    l.w[k] = splitmix(seed + i * 8 + k + p);
                IO<32, 0, 1>::store(a, l);
            }
        });
    g_sink.fetch_xor(acc, std::memory_order_relaxed);
}
int parse_dmode(const std::string& s) {
    return s == "r" || s == "read" ? 0 : s == "w" || s == "write" ? 1 : s == "rw" ? 2 : -1;
}
bool disturb_possible(Run& R, u64 wl, const char* what) {
    if (wl && R.layout.chunks[0].lines / wl >= 2)
        return true;
    R.log.emitf("%s: disturb needs window_mb small enough for >=2 windows per thread chunk; disturb disabled\n", what);
    return false;
}

// The registry: one row per algo, its entry point and the test keys it understands (a key in suite_data.cpp that
// no algo reads would be ignored without a word). A new algo is added here and nowhere else.
using Keys = std::set<std::string>;
static Keys keys_of(std::initializer_list<Keys> parts) {
    Keys all;
    for (const Keys& p : parts)
        all.insert(p.begin(), p.end());
    return all;
}
namespace {
struct Registry {
    std::map<std::string, AlgoFn> fns;
    std::map<std::string, Keys> keys;
    Registry() {
        const Keys common = {"algo", "quick", "enabled"};
        const Keys data = {"data", "seed", "seeds", "sat_width", "style", "victims", "pattern", "altshift", "modulo"};
        const Keys window = {"window_mb"};
        const Keys stride = {"stride"};
        auto add = [&](const char* name, AlgoFn fn, Keys k) {
            fns[name] = fn;
            keys[name] = std::move(k);
        };
        add("fill", algo_fill, keys_of({common, data, window, stride, FillOpts::keys()}));
        add("march", algo_march, keys_of({common, data, window, stride, MarchOpts::keys()}));
        add("hammer", algo_hammer, keys_of({common, data, window, HammerOpts::keys()}));
        add("copy", algo_copy, keys_of({common, data, window, CopyOpts::keys()}));
        add("chase", algo_chase, keys_of({common, window, ChaseOpts::keys()}));
        add("rwstorm", algo_rwstorm, keys_of({common, data, window, stride, RwstormOpts::keys()}));
        add("evolve", algo_evolve, keys_of({common, data, window, stride, EvolveOpts::keys()}));
        add("probe", algo_probe, keys_of({common, ProbeOpts::keys()}));
        add("pagemix", algo_pagemix, keys_of({common, PagemixOpts::keys()}));
        add("coherency", algo_coherency, keys_of({common, CoherencyOpts::keys()}));
    }
};
const Registry& registry() {
    static const Registry r;
    return r;
}
} // namespace

const std::map<std::string, AlgoFn>& algos() {
    return registry().fns;
}
const Keys& algo_keys(const std::string& algo) {
    static const Keys none;
    auto i = registry().keys.find(algo);
    return i == registry().keys.end() ? none : i->second;
}

// A key the test set itself must be one its algo understands.
std::vector<std::string> unknown_keys(const TestDef& t) {
    std::vector<std::string> bad;
    const std::string algo = t.algo();
    if (!algos().count(algo))
        return bad;
    const Keys& mine = algo_keys(algo);
    for (const auto& kv : t.p.m) {
        const std::string& k = kv.first;
        bool ok = mine.count(k) > 0;
        if (!ok && !t.own.count(k))
            for (const auto& a : algos())
                if (algo_keys(a.first).count(k)) {
                    ok = true;
                    break;
                }
        if (!ok)
            bad.push_back(k);
    }
    return bad;
}

// bad values Runs the option parsing of the test's algo (and the shared helpers it uses) once
std::vector<std::string> bad_values(const TestDef& t) {
    std::vector<std::string> out;
    const std::string algo = t.algo();
    if (!algos().count(algo))
        return out;
    Params P = t.p;
    P.test = t.name;
    P.bad.clear();
    Logger cap;
    cap.sink = [&](const std::string& s) {
        out.push_back(trim(s));
    };
    if (algo == "fill")
        FillOpts::from(P, cap);
    else if (algo == "march")
        MarchOpts::from(P, cap);
    else if (algo == "evolve")
        EvolveOpts::from(P, cap);
    else if (algo == "rwstorm")
        RwstormOpts::from(P, cap);
    else if (algo == "hammer")
        HammerOpts::from(P);
    else if (algo == "copy")
        CopyOpts::from(P);
    else if (algo == "chase")
        ChaseOpts::from(P);
    else if (algo == "probe")
        ProbeOpts::from(P);
    else if (algo == "pagemix")
        PagemixOpts::from(P);
    else if (algo == "coherency")
        CoherencyOpts::from(P);
    const Keys& mine = algo_keys(algo);
    if (mine.count("data"))
        build_vars(P, 0, Rng::Default, cap);
    if (mine.count("stride"))
        stride_list(P, true);
    if (mine.count("window_mb"))
        P.num("window_mb", 0);
    if (mine.count("width") && P.has("width")) { // dispatch() turns any other value into 32
        const u64 w = P.num("width", 32);
        if (w != 8 && w != 16 && w != 32)
            P.note_bad("key 'width': '" + P.str("width") + "' is not a bus width (use 8, 16 or 32)");
    }
    out.insert(out.end(), P.bad.begin(), P.bad.end());
    return out;
}

} // namespace ddr5
