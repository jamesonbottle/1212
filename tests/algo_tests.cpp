// algo_tests.cpp - unit tests for the algo module.
#include "test_harness.h"
#include "direct_run.h"
#include <cstring>
#include <functional>
#include <map>
#include <set>
#include <string>
#include "algos/algo_hammer.h"
#include "algos/algo_evolve.h"
#include "algos/algo_probe.h"
#include "engine/gen.h"
#include "engine/suite.h"
#include "algos/algo.h"

// Evolving data: generation rules and the property that makes a lost write visible
static void test_evolve() {
    const u64 seed = 0xABCDEF, maxp = 8, passes = 16, lines = 20000;
    u64 hist[9] = {};
    for (u64 g = 0; g < lines; g++) {
        u64 per = evo_period(g, seed, maxp);
        CHECK(per >= 1 && per <= maxp, "line %llu: period %llu out of range", (unsigned long long)g,
              (unsigned long long)per);
        hist[per <= maxp ? per : 0]++;
        u64 prev = 0, rewrites = 0;
        for (u64 p = 1; p <= passes; p++) {
            u64 gen = p / per;
            bool updated = p % per == 0;
            CHECK(gen >= prev && gen - prev <= 1 && updated == (gen != prev),
                  "line %llu pass %llu: generation %llu -> %llu, rewritten=%d", (unsigned long long)g,
                  (unsigned long long)p, (unsigned long long)prev, (unsigned long long)gen, (int)updated);
            rewrites += updated;
            prev = gen;
        }
        CHECK(rewrites == passes / per && rewrites >= 1, "line %llu (period %llu) rewritten %llu times in %llu passes",
              (unsigned long long)g, (unsigned long long)per, (unsigned long long)rewrites, (unsigned long long)passes);
    }
    for (u64 per = 1; per <= maxp; per++)
        CHECK(hist[per] > lines / maxp * 3 / 4 && hist[per] < lines / maxp * 5 / 4,
              "period %llu chosen by %llu of %llu lines (expected ~%llu)", (unsigned long long)per,
              (unsigned long long)hist[per], (unsigned long long)lines, (unsigned long long)(lines / maxp));
    // The per-pass table (EvoPass) must give exactly the direct arithmetic, with the table
    for (u64 mp : {(u64)1, (u64)2, (u64)8, EvoPass::kMax, EvoPass::kMax + 1, (u64)5000}) {
        EvoPass ep;
        ep.init(seed, mp);
        CHECK(ep.tab == (mp <= EvoPass::kMax), "maxp %llu: table mode is wrong", (unsigned long long)mp);
        u64 bad = 0, outside = 0;
        for (u64 pass = 0; pass <= 40; pass++) {
            ep.set(pass);
            for (u64 per = 1; per <= mp; per += (mp > 64 ? 37 : 1)) {
                Line a{}, b{};
                bad += ep.is_due(per) != (pass % per == 0);
                bad += ep.key(per) != evo_key(seed, pass / per);
                evo_make_k(11, ep.key(per), Rng::SplitMix, a);
                evo_make(11, pass / per, seed, Rng::SplitMix, b);
                bad += memcmp(&a, &b, kLineBytes) != 0;
            }
        }
        for (u64 g = 0; g < 5000; g++) {
            u64 per = evo_period(g, seed, mp);
            outside += per < 1 || per > mp;
        }
        CHECK(!bad, "maxp %llu: EvoPass differs from the direct arithmetic in %llu cases", (unsigned long long)mp,
              (unsigned long long)bad);
        CHECK(!outside, "maxp %llu: %llu periods outside 1..maxp", (unsigned long long)mp, (unsigned long long)outside);
    }
    const Rng rngs[] = {Rng::SplitMix, Rng::Murmur, Rng::XorShift};
    for (int mode = 0; mode < 3; mode++) {
        std::set<u64> seen;
        Line a{}, b{}, c{};
        evo_make(7, 3, seed, rngs[mode], a);
        evo_make(7, 3, seed, rngs[mode], b);
        evo_make(7, 2, seed, rngs[mode], c);
        CHECK(!memcmp(&a, &b, kLineBytes), "rng %d: evolving data must be a pure function of (line, generation, seed)",
              mode);
        CHECK(memcmp(&a, &c, kLineBytes) != 0,
              "rng %d: the previous generation must differ from the new one (otherwise a lost write goes unseen)",
              mode);
        size_t dup = 0;
        for (u64 g = 0; g < 500; g++)
            for (u64 gen = 0; gen < 16; gen++) {
                Line l{};
                evo_make(g, gen, seed, rngs[mode], l);
                dup += !seen.insert(l.w[0]).second;
            }
        CHECK(!dup, "rng %d: %zu (line, generation) pairs produced the same first qword", mode, dup);
    }
}

// algo_keys() (the registry in algo.cpp) holds the keys the shared helpers build_vars()
static void test_shared_key_sets() {
    using Cfg = std::map<std::string, std::string>;
    auto record = [](const std::function<void(const Params&)>& call) {
        std::set<std::string> seen;
        Params p;
        p.reads = &seen;
        call(p);
        return seen;
    };
    // build_vars reads other keys in each data mode, so drive every branch
    const std::vector<Cfg> dataCfgs = {{{"data", "sat"}, {"sat_width", "32 64"}, {"seed", "1"}},
                                       {{"data", "hash"}, {"seed", "1"}, {"seeds", "2"}},
                                       {{"data", "addr"}, {"seed", "1"}, {"seeds", "2"}},
                                       {{"style", "victim"}, {"victims", "1 2"}, {"altshift", "1"}, {"modulo", "2"}},
                                       {{"pattern", "0x1"}, {"altshift", "1"}, {"modulo", "2"}}};
    std::set<std::string> vars, strides, windows;
    for (const Cfg& c : dataCfgs) {
        std::set<std::string> seen = record([&](const Params& q) {
            Params p = q; // copies the recorder pointer
            p.m = c;
            build_vars(p, 0, Rng::Default, test_log);
        });
        vars.insert(seen.begin(), seen.end());
    }
    strides = record([](const Params& q) {
        Params p = q;
        p.m["stride"] = "4K";
        stride_list(p, true);
    });
    windows = record([](const Params& q) {
        Params p = q;
        p.m["window_mb"] = "64";
        Run R(test_log);
        R.layout.T = 1;
        R.window_lines(p);
    });
    // a recorder that saw nothing (or missed the obvious keys) would make every check below pass for no
    CHECK(vars.count("data") && vars.count("seeds") && vars.count("victims") && vars.count("modulo"),
          "build_vars key recorder missed keys it must see");
    CHECK(strides.count("stride") && windows.count("window_mb"), "stride/window key recorder saw nothing");

    // which algos call which helper (the algo_*.cpp files; see the comment at the top of each)
    struct Use {
        const char* helper;
        const std::set<std::string>* keys;
        std::vector<const char*> algos;
    };
    const Use uses[] = {
        {"build_vars", &vars, {"fill", "march", "evolve", "rwstorm", "copy", "hammer"}},
        {"stride_list", &strides, {"fill", "march", "evolve", "rwstorm"}},
        {"Run::window_lines", &windows, {"fill", "march", "evolve", "rwstorm", "copy", "hammer", "chase"}},
    };
    for (const Use& u : uses)
        for (const char* a : u.algos)
            for (const std::string& k : *u.keys)
                CHECK(algo_keys(a).count(k),
                      "algo '%s' calls %s, which reads key '%s', but algo_keys() does not list it", a, u.helper,
                      k.c_str());
}

// Values, not only keys: a typo such as "4KB" or "ture" must be reported
static void test_values() {
    struct Good {
        const char* s;
        u64 v;
    };
    const Good good[] = {{"4K", 4096},
                         {"2M", 2ull << 20},
                         {"1g", 1ull << 30},
                         {"0x10", 16},
                         {"0XfF", 255},
                         {" 7 ", 7},
                         {"0", 0},
                         {"18446744073709551615", ~0ull},
                         {"0xFFFFFFFFFFFFFFFF", ~0ull},
                         {"17179869183G", 17179869183ull << 30}};
    for (auto& g : good) {
        u64 v = 12345;
        CHECK(pnum_checked(g.s, v) && v == g.v, "pnum_checked('%s') must give %llu", g.s, (unsigned long long)g.v);
        CHECK(pnum(g.s) == g.v, "pnum('%s') changed for a valid value", g.s);
    }
    const char* bad[] = {"",
                         " ",
                         "4KB",
                         "abc",
                         "0x",
                         "0xG1",
                         "1.5G",
                         "-1",
                         "+1",
                         "99999999999999999999",
                         "0x10000000000000000",
                         "17179869184G",
                         "18446744073709551615K",
                         "K",
                         "1 2",
                         "0x10K"};
    for (const char* b : bad) {
        u64 v = 777;
        CHECK(!pnum_checked(b, v), "pnum_checked('%s') must reject it", b);
        CHECK(pnum(b) == 0, "pnum('%s') must give 0 for a bad value", b);
    }

    Params p;
    p.test = "demo";
    p.m["n"] = "4KB";
    p.m["ok"] = "4K";
    p.m["f1"] = "ture";
    p.m["f2"] = "Yes";
    p.m["f3"] = "off";
    p.m["list"] = "4K 12x 2M";
    CHECK(p.num("ok", 1) == 4096 && p.bad.empty(), "a valid number must not be recorded as bad");
    CHECK(p.flag("f2", false) && !p.flag("f3", true) && p.bad.empty(), "yes/off are valid flags");
    CHECK(p.num("n", 9) == 0 && p.bad.size() == 1, "a bad number must read as 0 and be recorded");
    CHECK(!p.flag("f1", true) && p.bad.size() == 2, "a misspelled flag must read as false and be recorded");
    CHECK(p.nums("list").size() == 3 && p.bad.size() == 3, "one bad item of a list must be recorded");
    CHECK(p.bad[0].find("test 'demo': key 'n': '4KB'") == 0, "message must name test, key and value: %s",
          p.bad[0].c_str());

    // the whole built-in suite is clean, and bad_values() sees the usual mistakes
    for (auto& t : builtin_suite())
        for (auto& m : bad_values(t))
            CHECK(false, "built-in suite: %s", m.c_str());
    auto mk = [](const char* algo, const char* k, const char* v) {
        TestDef t;
        t.name = "bad-demo";
        t.p.m["algo"] = algo;
        t.p.m[k] = v;
        return t;
    };
    struct Case {
        const char* algo;
        const char* key;
        const char* val;
        const char* expect; // text the report must contain
    };
    const Case cases[] = {
        {"evolve", "passes", "4KB", "key 'passes': '4KB'"},
        {"fill", "nt", "ture", "key 'nt': 'ture'"},
        {"fill", "order", "bogus", "unknown address order 'bogus'"},
        {"march", "march", "u(w0) D(abc)", "bad march element 'D(abc)'"},
        {"march", "march", "u(w0) X(r1.5)", "bad march element 'X(r1.5)'"},
        {"fill", "stride", "4K 1.5G", "key 'stride': '1.5G'"},
        {"fill", "window_mb", "-1", "key 'window_mb': '-1'"},
        {"fill", "pattern", "0xZZ", "key 'pattern': '0xZZ'"},
        {"hammer", "acts", "99999999999999999999", "key 'acts'"},
        {"coherency", "seconds", "3s", "key 'seconds': '3s'"},
        {"copy", "method", "memcpy movzb", "unknown copy method 'movzb'"},
        {"fill", "width", "12", "key 'width': '12' is not a bus width"},
        {"march", "march", "^(w0) >(r0)", "bad march element '>(r0)' (direction must be ^ or u, v or *)"},
        {"fill", "altshift", "6 64", "key 'altshift': 64 is not a bit of the line index"},
        {"march", "march", "^(w0) u(r0,w2)", "bad march op 'w2' in element 'u(r0,w2)'"},
        {"march", "march", "^(w0) u(r0,x1)", "bad march op 'x1' in element 'u(r0,x1)'"},
        {"march", "march", "^(w0) u(r0,w10)", "bad march op 'w10' in element 'u(r0,w10)'"},
        {"march", "march", "^(w0) u(r0,r)", "bad march op 'r' in element 'u(r0,r)'"},
        {"march", "march", "^(w0) u", "bad march element 'u'"},
    };
    for (auto& c : cases) {
        std::vector<std::string> r = bad_values(mk(c.algo, c.key, c.val));
        bool found = false;
        for (auto& m : r)
            found = found || (m.find(c.expect) != std::string::npos && m.find("test 'bad-demo'") != std::string::npos);
        CHECK(found, "%s %s=%s: bad_values must report '%s' with the test name (got %zu message(s): %s)", c.algo, c.key,
              c.val, c.expect, r.size(), r.empty() ? "" : r[0].c_str());
    }
    {
        TestDef t = mk("fill", "style", "victim");
        t.p.m["victims"] = "3 32";
        bool found = false;
        for (auto& m : bad_values(t))
            found = found || m.find("key 'victims': lane 32 does not exist") != std::string::npos;
        CHECK(found, "victims=32 must be reported");
    }
    {
        const Case fine[] = {{"copy", "method", "MEMCPY movsb NtCopy", ""},
                             {"fill", "width", "8", ""},
                             {"fill", "width", "16", ""},
                             {"fill", "width", "32", ""},
                             {"fill", "altshift", "0 63", ""},
                             {"march", "march", "*(w0) ^(r0,w1) u(r0) v(r1,w0) V(r0) D(5) X(r2)", ""}};
        for (auto& c : fine) {
            std::vector<std::string> r = bad_values(mk(c.algo, c.key, c.val));
            CHECK(r.empty(), "%s %s=%s is valid but bad_values says: %s", c.algo, c.key, c.val,
                  r.empty() ? "" : r[0].c_str());
        }
        TestDef t = mk("fill", "style", "victim");
        t.p.m["victims"] = "0 31";
        CHECK(bad_values(t).empty(), "victims 0 and 31 are valid");
    }
}

// G5: hammer and probe are not in the built-in suite: nothing in the CLI or the GUI starts them, they run only from a
// test someone adds to suite_data.cpp (README, "Extra algorithms"). These checks are what keeps them working.
static void test_extra_algos() {
    const auto ull = [](u64 v) {
        return (unsigned long long)v;
    };
    { // hammer: a clean region must stay clean; the aggressors are written, hammered, then put back
        DirectRun d = run_direct(algo_hammer, {{"rounds", "1"}, {"acts", "1000"}}, 0);
        CHECK(d.errors == 0, "hammer with the default sweep reported %llu bad lines on clean memory", ull(d.errors));
        // 64K rows make every job fit the 4 MB chunk, so the 9-sided jobs hammer too (at the default 256K / 1M row
        // strides they are skipped: their span is longer than the window)
        DirectRun r = run_direct(algo_hammer,
                                 {{"rowstride", "64K"}, {"aggressors", "2 9"}, {"rounds", "2"}, {"acts", "1000"}}, 0);
        CHECK(r.errors == 0, "hammer 2 and 9 sided reported %llu bad lines: an aggressor was not restored",
              ull(r.errors));
        CHECK(r.total == 2048 && r.covered == r.total,
              "hammer 2 and 9 sided: the victim check covered %llu of %llu pages", ull(r.covered), ull(r.total));
        // a Stop inside the activation loop must end it at once, restore the aggressors and check nothing
        DirectRun s =
            run_direct(algo_hammer,
                       {{"rowstride", "64K"}, {"aggressors", "2"}, {"rounds", "1"}, {"acts", "2000000000"}}, 3, 8, 150);
        CHECK(s.seconds < 10.0, "hammer took %.1f s to stop inside its activation loop", s.seconds);
        CHECK(s.errors == 0,
              "hammer stopped in the activation loop reported %llu bad lines (a Stop must not look like an error)",
              ull(s.errors));
        CHECK(s.covered == 0, "hammer stopped in the activation loop marked %llu pages", ull(s.covered));
    }
    { // probe: informational (no pass / fail), reads only, one thread
        DirectRun p = run_direct(algo_probe, {{"stride", "64 4K 16M"}, {"samples", "1000"}}, 0);
        CHECK(p.errors == 0 && p.covered == 0, "probe reported %llu bad lines and marked %llu pages", ull(p.errors),
              ull(p.covered));
        CHECK(p.untouched, "probe changed the memory it measures (it must only read)");
        CHECK(p.log.find("TSC ") != std::string::npos, "probe printed no TSC calibration line: %s", p.log.c_str());
        CHECK(p.log.find("    64 ") != std::string::npos && p.log.find("    4096 ") != std::string::npos,
              "probe table lacks the 64 B or 4096 B stride: %s", p.log.c_str());
        CHECK(p.log.find("16777216") == std::string::npos, "probe measured a stride longer than its chunk: %s",
              p.log.c_str());
        CHECK(p.log.find("slow - fast") != std::string::npos || p.log.find("NOT resolvable") != std::string::npos,
              "probe gave neither of its two verdicts: %s", p.log.c_str());
        // only strides the chunk cannot hold: no measurements, so nothing is printed (and no out-of-range read)
        DirectRun big = run_direct(algo_probe, {{"stride", "16M"}, {"samples", "1000"}}, 0);
        CHECK(big.log.empty() && big.untouched, "probe with no usable stride printed: %s", big.log.c_str());
        // Stop already set: the sweep is skipped
        DirectRun z = run_direct(algo_probe, {{"stride", "64"}, {"samples", "1000"}}, 1);
        CHECK(z.log.empty() && z.errors == 0, "probe with Stop set printed or failed: %s", z.log.c_str());
        // Stop during a very long sweep: back within seconds, with the table of what was measured
        DirectRun s = run_direct(algo_probe, {{"stride", "64"}, {"samples", "2000000000"}}, 3, 8, 250);
        CHECK(s.seconds < 10.0, "probe took %.1f s to stop", s.seconds);
        CHECK(s.untouched && s.errors == 0, "probe stopped mid-sweep changed memory or failed");
    }
}

void run_algo_tests() {
    test_evolve();
    test_shared_key_sets();
    test_values();
    test_extra_algos();
}
