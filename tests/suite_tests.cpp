// suite_tests.cpp - unit tests for the suite module.
#include "test_harness.h"
#include <set>
#include "algos/algo_march.h"
#include "engine/gen.h"
#include "engine/suite.h"
#include "engine/suite_summary.h"

// Every style / pattern name used by the built-in suite expands to at least one variant
TEST_CASE("suite.suite_parses") {
    std::vector<TestDef> tests = builtin_suite();
    CHECK_MESSAGE(tests.size() == 28, "expected 28 tests, got " << tests.size());
    size_t quick = 0;
    for (auto& t : tests)
        quick += t.p.flag("quick", false);
    CHECK_MESSAGE(quick == 12, "expected 12 quick tests, got " << quick);
    for (auto& t : tests) {
        const std::string algo = t.algo();
        CHECK_MESSAGE(algos().count(algo) == 1,
                      "test '" << t.name.c_str() << "': unknown algo '" << algo.c_str() << "'");
        if (algo == "fill" || algo == "march" || algo == "rwstorm" || algo == "evolve" || algo == "copy" ||
            algo == "chase")
            CHECK_MESSAGE(!build_vars(t.p, 0, Rng::Default, test_log).empty(),
                          "test '" << t.name.c_str() << "': no data variants (typo in data/style/pattern?)");
        if (algo == "march")
            CHECK_MESSAGE(!parse_march_variants(t.p.str("march"), test_log).empty(),
                          "test '" << t.name.c_str() << "': march parses to nothing");
    }
}

// A misspelled key in the suite is ignored without a word
TEST_CASE("suite.suite_keys") {
    std::vector<TestDef> tests = builtin_suite();
    for (auto& t : tests)
        for (auto& k : unknown_keys(t))
            CHECK_MESSAGE(false, "test '" << t.name.c_str() << "': key '" << k.c_str() << "' is not read by algo '"
                                          << t.algo().c_str() << "' (typo in suite_data.cpp?)");
    for (auto& a : algos())
        CHECK_MESSAGE((!algo_keys(a.first).empty() && algo_keys(a.first).count("algo")),
                      "algo '" << a.first.c_str() << "' has no key list");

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
        CHECK_MESSAGE(unknown_keys(t2[0]) == std::vector<std::string>({"widht", "windw_mb"}),
                      "march test: wrong key report");
        CHECK_MESSAGE(unknown_keys(t2[1]) == std::vector<std::string>({"widht", "window_mb"}),
                      "pagemix test: wrong key report");
        CHECK_MESSAGE(unknown_keys(t2[2]) == std::vector<std::string>({"widht"}), "chase test: wrong key report");
    }
}

TEST_CASE("suite.cache_override") {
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
        CHECK_MESSAGE(sel.size() == 28, "--cache " << m.name << ": expected all 28 tests selected, got " << sel.size());
        for (auto& t : sel) {
            const std::string algo = t.algo();
            const auto& keys = algo_keys(algo);
            if (keys.count("flush")) {
                seenFlush.insert(algo);
                CHECK_MESSAGE(t.p.str("flush") == m.flush, "--cache " << m.name << ": test '" << t.name.c_str()
                                                                      << "' (algo " << algo.c_str() << ") has flush='"
                                                                      << t.p.str("flush").c_str() << "', expected '"
                                                                      << m.flush << "'");
            }
            if (keys.count("nt")) {
                seenNt.insert(algo);
                CHECK_MESSAGE(t.p.str("nt") == m.nt, "--cache " << m.name << ": test '" << t.name.c_str() << "' (algo "
                                                                << algo.c_str() << ") has nt='" << t.p.str("nt").c_str()
                                                                << "', expected '" << m.nt << "'");
            }
            // an algo without the key must not gain it from the override (kDefaults may give it flush
            if (!keys.count("nt"))
                CHECK_MESSAGE(!t.p.has("nt"), "--cache " << m.name << ": test '" << t.name.c_str() << "' (algo "
                                                         << algo.c_str() << ") gained an nt key it does not read");
        }
    }
    for (const char* a : {"fill", "march", "rwstorm", "evolve"}) {
        CHECK_MESSAGE(seenFlush.count(a), "--cache check never saw algo '" << a << "' with a flush key");
        CHECK_MESSAGE(seenNt.count(a), "--cache check never saw algo '" << a << "' with an nt key");
    }

    // Default leaves the suite's own values alone
    Settings d;
    std::vector<TestDef> base = builtin_suite(), sel = select_tests(d, builtin_suite());
    for (size_t i = 0; i < sel.size() && i < base.size(); i++)
        CHECK_MESSAGE(sel[i].p.m == base[i].p.m,
                      "--cache default changed the parameters of test '" << sel[i].name.c_str() << "'");
}

// The final summary of a run on memory that was not locked (--allow-unlocked) is captured here as text.
static std::string summary_text(bool memLocked) {
    std::string text;
    Logger lg;
    lg.sink = [&](const std::string& s) {
        text += s;
    };
    Run R(lg);
    R.cover.reset(8ull << 20);
    const Cfg cfg;
    print_final_summary(R, cfg, SuiteOutcome{1.0, false, 8ull << 20, 0x1234, 0, memLocked}, {});
    return text;
}

// Memory that could not be locked is named at the start of the run. A later reader of the log header or of the summary
// alone must see it too, or "no errors" reads as a pass of a RAM test (docs/fix-list.md #1).
TEST_CASE("suite.unlocked_memory_is_repeated") {
    const std::string hdrLocked = run_header(1ull << 30, 4, 0xABCD, true);
    const std::string hdrOpen = run_header(1ull << 30, 4, 0xABCD, false);
    CHECK_MESSAGE(hdrLocked.find("NOT locked") == std::string::npos, "locked header: " << hdrLocked.c_str());
    CHECK_MESSAGE(hdrOpen.find("memory NOT locked") != std::string::npos, "unlocked header: " << hdrOpen.c_str());
    // both stay one line with the fields the selftest and the user look for
    for (const std::string* h : {&hdrLocked, &hdrOpen}) {
        CHECK_MESSAGE((h->rfind("---- ddr5test run, 1.00 GiB, 4 threads, seed 0x000000000000ABCD, version ", 0) == 0),
                      "header start: " << h->c_str());
        CHECK_MESSAGE((h->size() > 6 && h->compare(h->size() - 6, 6, " ----\n") == 0), "header end: " << h->c_str());
        CHECK_MESSAGE(h->find('\n') == h->size() - 1, "header is more than one line: " << h->c_str());
    }

    const std::string sumLocked = summary_text(true), sumOpen = summary_text(false);
    CHECK_MESSAGE(sumLocked.find("NOT locked") == std::string::npos, "locked summary:\n" << sumLocked.c_str());
    const size_t warn = sumOpen.find("WARNING: the memory was NOT locked into RAM");
    CHECK_MESSAGE(warn != std::string::npos, "unlocked summary has no warning:\n" << sumOpen.c_str());
    // the warning sits right under the verdict line, before the coverage line, and does not change the verdict
    const size_t verdict = sumOpen.find("finished in 1s: no errors");
    const size_t coverage = sumOpen.find("total coverage:");
    CHECK_MESSAGE((verdict != std::string::npos && verdict < warn), "verdict line missing or after the warning");
    CHECK_MESSAGE((coverage != std::string::npos && warn < coverage), "warning is not before the coverage line");
    // nothing else differs
    std::string stripped = sumOpen;
    if (warn != std::string::npos)
        stripped.erase(warn, stripped.find('\n', warn) + 1 - warn);
    CHECK_MESSAGE(stripped == sumLocked, "the summaries differ in more than the warning:\n"
                                             << sumLocked.c_str() << "---\n"
                                             << sumOpen.c_str());
}
