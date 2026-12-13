// algo_opts_tests.cpp - unit tests for the algo opts module.
#include "test_harness.h"
#include <functional>
#include <map>
#include <set>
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

// Every key an XOpts lists must change what XOpts::from() returns
static void check_opts_keys(const char* algo, const std::set<std::string>& keys,
                            const std::map<std::string, std::string>& sample,
                            const std::function<std::string(const Params&)>& sig,
                            const std::map<std::string, std::string>& base = {}) {
    Params b0;
    b0.m = base; // a config that makes every other key matter (march
    std::string d = sig(b0);
    for (const std::string& k : keys) {
        auto it = sample.find(k);
        CHECK_MESSAGE(it != sample.end(), "" << algo << ": test has no sample value for key '" << k.c_str() << "'");
        if (it == sample.end())
            continue;
        Params one = b0;
        one.m[k] = it->second;
        CHECK_MESSAGE(sig(one) != d,
                      "" << algo << " key '" << k.c_str() << "' changes nothing in " << algo << "Opts::from");
    }
    for (auto& kv : sample)
        CHECK_MESSAGE(keys.count(kv.first),
                      "" << algo << ": sample key '" << kv.first.c_str() << "' is not in " << algo << "Opts::keys()");
}

// FillOpts::from() replaced the P.* reads of algo_fill
static std::string fill_sig(const FillOpts& o) {
    std::string s = std::to_string((int)o.write.k) + (o.write.rev ? "r " : "f ") + std::to_string((int)o.verify.k) +
                    (o.verify.rev ? "r " : "f ");
    s += std::to_string(o.strided) + std::to_string(o.both) + std::to_string(o.cross) + std::to_string(o.nt) +
         std::to_string(o.flush) + " w" + std::to_string(o.width) + " r" + std::to_string(o.reads) + " p" +
         std::to_string(o.disturb_passes) + " s";
    for (u64 v : o.strides)
        s += std::to_string(v) + ",";
    s += " d";
    for (u64 v : o.dwell_ms)
        s += std::to_string(v) + ",";
    s += " m";
    for (int v : o.disturb)
        s += std::to_string(v) + ",";
    return s;
}

TEST_CASE("algo_opts.fill_opts") {
    Params none;
    FillOpts d = FillOpts::from(none, test_log);
    CHECK_MESSAGE(fill_sig(d) == "0f 0f 00001 w32 r1 p2 s1, d0, m-1,",
                  "fill defaults changed: " << fill_sig(d).c_str());

    Params p;
    p.m = {{"order", "down"},
           {"verify_order", "stride"},
           {"stride", "4K 8K"},
           {"both", "yes"},
           {"cross", "1"},
           {"width", "64"},
           {"nt", "on"},
           {"flush", "no"},
           {"reads", "0"},
           {"dwell_ms", "5, 10"},
           {"disturb", "r bogus rw"},
           {"disturb_passes", "0"}};
    FillOpts o = FillOpts::from(p, test_log);
    CHECK_MESSAGE(fill_sig(o) == "0r 1f 11110 w64 r1 p1 s64,128, d5,10, m0,2,",
                  "fill options misparsed: " << fill_sig(o).c_str());
    Params e;
    e.m = {{"dwell_ms", ""}, {"disturb", "bogus"}};
    CHECK_MESSAGE(fill_sig(FillOpts::from(e, test_log)) == fill_sig(d),
                  "empty dwell_ms / unknown-only disturb must fall back");
    // verify_order follows order unless it is set itself
    Params f;
    f.m = {{"order", "random"}};
    FillOpts of = FillOpts::from(f, test_log);
    CHECK_MESSAGE((of.write.k == Order::RANDOM && of.verify.k == Order::RANDOM), "verify_order must default to order");

    check_opts_keys("Fill", FillOpts::keys(),
                    {{"both", "1"},
                     {"cross", "1"},
                     {"disturb", "rw"},
                     {"disturb_passes", "5"},
                     {"dwell_ms", "7"},
                     {"flush", "0"},
                     {"nt", "1"},
                     {"order", "rev"},
                     {"reads", "3"},
                     {"verify_order", "random"},
                     {"width", "128"}},
                    [](const Params& p) { return fill_sig(FillOpts::from(p, test_log)); });
}

// MarchOpts::from(): defaults, parsing, and the one ordering that matters
static std::string march_sig(const MarchOpts& o) {
    std::string s = "v";
    for (auto& v : o.variants)
        s += v.label + ":" + std::to_string(v.els.size()) + ",";
    s += " o";
    for (auto& on : o.orders)
        s += on.first + ":" + std::to_string((int)on.second.k) + (on.second.rev ? "r" : "f") + ",";
    s += " s";
    for (u64 v : o.strides)
        s += std::to_string(v) + ",";
    s += " b";
    for (u64 v : o.bursts)
        s += std::to_string(v) + ",";
    return s + " " + std::to_string(o.anyDist) + std::to_string(o.nt) + std::to_string(o.flush) + " w" +
           std::to_string(o.width);
}

TEST_CASE("algo_opts.march_opts") {
    std::string said;
    Logger cap;
    cap.sink = [&](const std::string& t) {
        said += t;
    };
    Params empty;
    empty.m = {{"order", "bogus"}, {"burst", "4"}};
    MarchOpts e = MarchOpts::from(empty, cap);
    CHECK_MESSAGE((e.variants.empty() && e.orders.empty() && e.bursts.empty() && said.empty()),
                  "no march elements: nothing after `march` may be parsed or reported (said '" << said.c_str() << "')");

    Params d;
    d.m = {{"march", "u(w0) v(r0,w1) X(r2) D(10)"}};
    MarchOpts o = MarchOpts::from(d, cap);
    CHECK_MESSAGE(march_sig(o) == "vmarch1:4, oseq:0f, s1, b1, 101 w32",
                  "march defaults changed: " << march_sig(o).c_str());

    Params p;
    p.m = {{"march", "a=u(w0) | b=v(r0)"},
           {"order", "stride bogus down"},
           {"stride", "4K"},
           {"burst", "2, 8"},
           {"width", "64"},
           {"nt", "1"},
           {"flush", "0"}};
    said.clear();
    MarchOpts q = MarchOpts::from(p, cap);
    CHECK_MESSAGE(march_sig(q) == "va:1,b:1, ostride:1f,down:0r, s64, b2,8, 010 w64",
                  "march options misparsed: " << march_sig(q).c_str());
    CHECK_MESSAGE(said == "bad order 'bogus'\n", "march: wrong message for a bad order: '" << said.c_str() << "'");

    check_opts_keys(
        "March", MarchOpts::keys(),
        {{"burst", "4"}, {"flush", "0"}, {"march", "u(w0) v(r0)"}, {"nt", "1"}, {"order", "rev"}, {"width", "64"}},
        [&](const Params& p2) { return march_sig(MarchOpts::from(p2, cap)); }, {{"march", "u(w0)"}});
}

// HammerOpts::from(): defaults, parsing.
static std::string hammer_sig(const HammerOpts& o) {
    std::string s = "r";
    for (u64 v : o.rowstride)
        s += std::to_string(v) + ",";
    s += " a";
    for (u64 v : o.aggressors)
        s += std::to_string(v) + ",";
    return s + " acts" + std::to_string(o.acts) + " rounds" + std::to_string(o.rounds);
}

TEST_CASE("algo_opts.hammer_opts") {
    CHECK_MESSAGE(hammer_sig(HammerOpts::from(Params())) == "r262144,1048576, a2,9, acts400000 rounds24",
                  "hammer defaults changed: " << hammer_sig(HammerOpts::from(Params())).c_str());
    Params p;
    p.m = {{"rowstride", "64K, 2M"}, {"aggressors", "3"}, {"acts", "1K"}, {"rounds", "0"}};
    CHECK_MESSAGE(hammer_sig(HammerOpts::from(p)) == "r65536,2097152, a3, acts1024 rounds0",
                  "hammer options misparsed: " << hammer_sig(HammerOpts::from(p)).c_str());
    check_opts_keys("Hammer", HammerOpts::keys(),
                    {{"acts", "5"}, {"aggressors", "3"}, {"rounds", "2"}, {"rowstride", "64K"}},
                    [](const Params& q) { return hammer_sig(HammerOpts::from(q)); });
}

// CopyOpts::from(): defaults, the block clamp, method words keep their case (labels print them).
static std::string copy_sig(const CopyOpts& o) {
    std::string s = "m";
    for (auto& v : o.methods)
        s += v + ",";
    return s + " block" + std::to_string(o.block);
}

TEST_CASE("algo_opts.copy_opts") {
    CHECK_MESSAGE(copy_sig(CopyOpts::from(Params())) == "mmemcpy,movsb,ntcopy, block65536",
                  "copy defaults changed: " << copy_sig(CopyOpts::from(Params())).c_str());
    Params p;
    p.m = {{"method", "ntcopy MemCpy"}, {"block", "1K"}};
    CHECK_MESSAGE(copy_sig(CopyOpts::from(p)) == "mntcopy,MemCpy, block1024",
                  "copy options misparsed: " << copy_sig(CopyOpts::from(p)).c_str());
    Params tiny;
    tiny.m = {{"block", "0"}};
    CHECK_MESSAGE(CopyOpts::from(tiny).block == 64, "copy block must clamp to one line");
    check_opts_keys("Copy", CopyOpts::keys(), {{"block", "4K"}, {"method", "movsb"}},
                    [](const Params& q) { return copy_sig(CopyOpts::from(q)); });
}

// ChaseOpts::from(): defaults, the empty-list fallback and the seeds clamp.
static std::string chase_sig(const ChaseOpts& o) {
    std::string s = "mlp";
    for (u64 v : o.mlp)
        s += std::to_string(v) + ",";
    return s + " seeds" + std::to_string(o.seeds);
}

TEST_CASE("algo_opts.chase_opts") {
    CHECK_MESSAGE(chase_sig(ChaseOpts::from(Params())) == "mlp12, seeds2",
                  "chase defaults changed: " << chase_sig(ChaseOpts::from(Params())).c_str());
    Params p;
    p.m = {{"mlp", "4 16"}, {"seeds", "0"}};
    CHECK_MESSAGE(chase_sig(ChaseOpts::from(p)) == "mlp4,16, seeds1",
                  "chase options misparsed: " << chase_sig(ChaseOpts::from(p)).c_str());
    Params e;
    e.m = {{"mlp", ""}};
    CHECK_MESSAGE(chase_sig(ChaseOpts::from(e)) == "mlp12, seeds2", "an empty mlp list must fall back to 12");
    check_opts_keys("Chase", ChaseOpts::keys(), {{"mlp", "4"}, {"seeds", "5"}},
                    [](const Params& q) { return chase_sig(ChaseOpts::from(q)); });
}

// RwstormOpts::from(): defaults (writer order random, reader order seq), parsing, clamp.
static std::string rwstorm_sig(const RwstormOpts& o) {
    std::string s = std::to_string((int)o.write.k) + (o.write.rev ? "r " : "f ") + std::to_string((int)o.verify.k) +
                    (o.verify.rev ? "r" : "f") + " s";
    for (u64 v : o.strides)
        s += std::to_string(v) + ",";
    return s + " w" + std::to_string(o.width) + " nt" + std::to_string(o.nt) + " fl" + std::to_string(o.flush) + " p" +
           std::to_string(o.passes);
}

TEST_CASE("algo_opts.rwstorm_opts") {
    CHECK_MESSAGE(rwstorm_sig(RwstormOpts::from(Params(), test_log)) == "2f 0f s1, w32 nt0 fl1 p4",
                  "rwstorm defaults changed: " << rwstorm_sig(RwstormOpts::from(Params(), test_log)).c_str());
    Params p;
    p.m = {{"order", "stride"}, {"verify_order", "down"}, {"stride", "4K 8K"}, {"width", "16"},
           {"nt", "1"},         {"flush", "0"},           {"passes", "0"}};
    CHECK_MESSAGE(rwstorm_sig(RwstormOpts::from(p, test_log)) == "1f 0r s64,128, w16 nt1 fl0 p1",
                  "rwstorm options misparsed: " << rwstorm_sig(RwstormOpts::from(p, test_log)).c_str());
    check_opts_keys(
        "Rwstorm", RwstormOpts::keys(),
        {{"flush", "0"}, {"nt", "1"}, {"order", "rev"}, {"passes", "9"}, {"verify_order", "random"}, {"width", "64"}},
        [](const Params& q) { return rwstorm_sig(RwstormOpts::from(q, test_log)); });
}

// EvolveOpts::from(): defaults (writes random, reads seq, 16 passes, periods 1..8), parsing, clamps.
static std::string evolve_sig(const EvolveOpts& o) {
    std::string s = std::to_string((int)o.write.k) + (o.write.rev ? "r " : "f ") + std::to_string((int)o.verify.k) +
                    (o.verify.rev ? "r" : "f") + " s";
    for (u64 v : o.strides)
        s += std::to_string(v) + ",";
    return s + " w" + std::to_string(o.width) + " nt" + std::to_string(o.nt) + " fl" + std::to_string(o.flush) + " x" +
           std::to_string(o.cross) + " p" + std::to_string(o.passes) + " per" + std::to_string(o.period);
}

TEST_CASE("algo_opts.evolve_opts") {
    CHECK_MESSAGE(evolve_sig(EvolveOpts::from(Params(), test_log)) == "2f 0f s1, w32 nt0 fl1 x0 p16 per8",
                  "evolve defaults changed: " << evolve_sig(EvolveOpts::from(Params(), test_log)).c_str());
    Params p;
    p.m = {{"order", "stride"}, {"verify_order", "down"}, {"stride", "4K"}, {"width", "16"}, {"nt", "1"},
           {"flush", "0"},      {"cross", "1"},           {"passes", "0"},  {"period", "0"}};
    CHECK_MESSAGE(evolve_sig(EvolveOpts::from(p, test_log)) == "1f 0r s64, w16 nt1 fl0 x1 p1 per1",
                  "evolve options misparsed: " << evolve_sig(EvolveOpts::from(p, test_log)).c_str());
    check_opts_keys("Evolve", EvolveOpts::keys(),
                    {{"cross", "1"},
                     {"flush", "0"},
                     {"nt", "1"},
                     {"order", "rev"},
                     {"passes", "9"},
                     {"period", "3"},
                     {"verify_order", "random"},
                     {"width", "64"}},
                    [](const Params& q) { return evolve_sig(EvolveOpts::from(q, test_log)); });
}

// ProbeOpts::from(): the default stride sweep (64 B .. 16 MB), parsing, the sample clamp.
static std::string probe_sig(const ProbeOpts& o) {
    std::string s = "st";
    for (u64 v : o.stride)
        s += std::to_string(v) + ",";
    return s + " n" + std::to_string(o.samples);
}

TEST_CASE("algo_opts.probe_opts") {
    ProbeOpts d = ProbeOpts::from(Params());
    CHECK_MESSAGE((d.stride.size() == 19 && d.stride.front() == 64 && d.stride[4] == 1024 &&
                   d.stride.back() == 16u << 20 && d.samples == 20000),
                  "probe defaults changed: " << probe_sig(d).c_str());
    Params p;
    p.m = {{"stride", "4K, 64K"}, {"samples", "10"}};
    CHECK_MESSAGE(probe_sig(ProbeOpts::from(p)) == "st4096,65536, n1000",
                  "probe options misparsed: " << probe_sig(ProbeOpts::from(p)).c_str());
    check_opts_keys("Probe", ProbeOpts::keys(), {{"samples", "5000"}, {"stride", "4K"}},
                    [](const Params& q) { return probe_sig(ProbeOpts::from(q)); });
}

// PagemixOpts::from(): default 30 s, parsing.
static std::string pagemix_sig(const PagemixOpts& o) {
    return "sec" + std::to_string((long long)o.seconds);
}

TEST_CASE("algo_opts.pagemix_opts") {
    CHECK_MESSAGE(pagemix_sig(PagemixOpts::from(Params())) == "sec30",
                  "pagemix default changed: " << pagemix_sig(PagemixOpts::from(Params())).c_str());
    Params p;
    p.m = {{"seconds", "5"}};
    CHECK_MESSAGE(pagemix_sig(PagemixOpts::from(p)) == "sec5", "pagemix seconds misparsed");
    check_opts_keys("Pagemix", PagemixOpts::keys(), {{"seconds", "7"}},
                    [](const Params& q) { return pagemix_sig(PagemixOpts::from(q)); });
}

// CoherencyOpts::from(): defaults (lines 2 8 64, 1000 increments, 8 s), parsing, the inc clamp.
static std::string coherency_sig(const CoherencyOpts& o) {
    std::string s = "l";
    for (u64 v : o.lines)
        s += std::to_string(v) + ",";
    return s + " inc" + std::to_string(o.inc) + " sec" + std::to_string((long long)o.seconds);
}

TEST_CASE("algo_opts.coherency_opts") {
    CHECK_MESSAGE(coherency_sig(CoherencyOpts::from(Params())) == "l2,8,64, inc1000 sec8",
                  "coherency defaults changed: " << coherency_sig(CoherencyOpts::from(Params())).c_str());
    Params p;
    p.m = {{"lines", "4, 16"}, {"inc", "0"}, {"seconds", "2"}};
    CHECK_MESSAGE(coherency_sig(CoherencyOpts::from(p)) == "l4,16, inc1 sec2",
                  "coherency options misparsed: " << coherency_sig(CoherencyOpts::from(p)).c_str());
    check_opts_keys("Coherency", CoherencyOpts::keys(), {{"inc", "50"}, {"lines", "4"}, {"seconds", "3"}},
                    [](const Params& q) { return coherency_sig(CoherencyOpts::from(q)); });
}
