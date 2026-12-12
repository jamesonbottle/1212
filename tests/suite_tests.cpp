// suite_tests.cpp - unit tests for the suite module.
#include "test_harness.h"
#include <set>
#include "algos/algo_march.h"
#include "engine/gen.h"
#include "engine/suite.h"

// Every style / pattern name used by the built-in suite expands to at least one variant
static void test_suite_parses() {
    std::vector<TestDef> tests = builtin_suite();
    CHECK(tests.size() == 28, "expected 28 tests, got %zu", tests.size());
    size_t quick = 0;
    for (auto& t : tests)
        quick += t.p.flag("quick", false);
    CHECK(quick == 12, "expected 12 quick tests, got %zu", quick);
    for (auto& t : tests) {
        const std::string algo = t.algo();
        CHECK(algos().count(algo) == 1, "test '%s': unknown algo '%s'", t.name.c_str(), algo.c_str());
        if (algo == "fill" || algo == "march" || algo == "rwstorm" || algo == "evolve" || algo == "copy" ||
            algo == "chase")
            CHECK(!build_vars(t.p, 0, Rng::Default, test_log).empty(),
                  "test '%s': no data variants (typo in data/style/pattern?)", t.name.c_str());
        if (algo == "march")
            CHECK(!parse_march_variants(t.p.str("march"), test_log).empty(), "test '%s': march parses to nothing",
                  t.name.c_str());
    }
}

// A misspelled key in the suite is ignored without a word
static void test_suite_keys() {
    std::vector<TestDef> tests = builtin_suite();
    for (auto& t : tests)
        for (auto& k : unknown_keys(t))
            CHECK(false, "test '%s': key '%s' is not read by algo '%s' (typo in suite_data.cpp?)", t.name.c_str(),
                  k.c_str(), t.algo().c_str());
    for (auto& a : algos())
        CHECK(!algo_keys(a.first).empty() && algo_keys(a.first).count("algo"), "algo '%s' has no key list",
              a.first.c_str());

    // a typo in a key every test inherits, one in a test's own keys
    auto mk = [](const char* algo, std::initializer_list<const char*> own) {
        TestDef t;
        t.p.m["width"] = "32";
        t.p.m["widht"] = "32"; // typo in the inherited defaults
        t.p.m["algo"] = algo;
        for (const char* k : own) {
            t.p.m[k] = "8";
            t.own.insert(k);
        }
        return t;
    };
    std::vector<TestDef> t2 = {mk("march", {"windw_mb", "window_mb"}), mk("pagemix", {"window_mb", "seconds"}),
                               mk("chase", {"mlp"})};
    if (t2.size() == 3) {
        CHECK(unknown_keys(t2[0]) == std::vector<std::string>({"widht", "windw_mb"}), "march test: wrong key report");
        CHECK(unknown_keys(t2[1]) == std::vector<std::string>({"widht", "window_mb"}),
              "pagemix test: wrong key report");
        CHECK(unknown_keys(t2[2]) == std::vector<std::string>({"widht"}), "chase test: wrong key report");
    }
}

static void test_cache_override() {
    const struct {
        CacheMode mode;
        const char* flush;
        const char* nt;
        const char* name;
    } modes[] = {{CacheMode::Bypass, "1", "0", "bypass"},
                 {CacheMode::Cached, "0", "0", "cached"},
                 {CacheMode::NonTemporal, "0", "1", "nt"}};
    std::set<std::string> seenFlush, seenNt; // algos that took part, to show the check is not vacuous
    for (const auto& m : modes) {
        Settings s;
        s.cacheMode = m.mode;
        std::vector<TestDef> sel = select_tests(s, builtin_suite());
        CHECK(sel.size() == 28, "--cache %s: expected all 28 tests selected, got %zu", m.name, sel.size());
        for (auto& t : sel) {
            const std::string algo = t.algo();
            const auto& keys = algo_keys(algo);
            if (keys.count("flush")) {
                seenFlush.insert(algo);
                CHECK(t.p.str("flush") == m.flush, "--cache %s: test '%s' (algo %s) has flush='%s', expected '%s'",
                      m.name, t.name.c_str(), algo.c_str(), t.p.str("flush").c_str(), m.flush);
            }
            if (keys.count("nt")) {
                seenNt.insert(algo);
                CHECK(t.p.str("nt") == m.nt, "--cache %s: test '%s' (algo %s) has nt='%s', expected '%s'", m.name,
                      t.name.c_str(), algo.c_str(), t.p.str("nt").c_str(), m.nt);
            }
            // an algo without the key must not gain it from the override (kDefaults may give it flush
            if (!keys.count("nt"))
                CHECK(!t.p.has("nt"), "--cache %s: test '%s' (algo %s) gained an nt key it does not read", m.name,
                      t.name.c_str(), algo.c_str());
        }
    }
    for (const char* a : {"fill", "march", "rwstorm", "evolve"}) {
        CHECK(seenFlush.count(a), "--cache check never saw algo '%s' with a flush key", a);
        CHECK(seenNt.count(a), "--cache check never saw algo '%s' with an nt key", a);
    }

    // Default leaves the suite's own values alone
    Settings d;
    std::vector<TestDef> base = builtin_suite(), sel = select_tests(d, builtin_suite());
    for (size_t i = 0; i < sel.size() && i < base.size(); i++)
        CHECK(sel[i].p.m == base[i].p.m, "--cache default changed the parameters of test '%s'", sel[i].name.c_str());
}

void run_suite_tests() {
    test_suite_parses();
    test_suite_keys();
    test_cache_override();
}
