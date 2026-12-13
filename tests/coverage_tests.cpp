// coverage_tests.cpp - unit tests for the coverage module.
#include "test_harness.h"
#include "direct_run.h"
#include <atomic>
#include <chrono>
#include <cstring>
#include <map>
#include <string>
#include <thread>
#include "algos/algo_hammer.h"
#include "algos/algo_chase.h"
#include "algos/algo_pagemix.h"
#include "algos/algo_coherency.h"
#include "engine/suite.h"
#include "engine/coverage.h"

// CoverageMap (E2a): one bit per whole 4 KiB page
TEST_CASE("coverage.coverage_map") {
    const u64 P = kPageBytes;
    {
        CoverageMap m;
        m.reset(10 * P + 100);
        CHECK_MESSAGE((m.pages_total() == 10 && m.pages_covered() == 0 && m.percent() == 0.0),
                      "reset: total=" << (unsigned long long)m.pages_total()
                                      << " covered=" << (unsigned long long)m.pages_covered());
        m.reset(P - 1);
        CHECK_MESSAGE((m.pages_total() == 0 && m.percent() == 0.0 && m.first_unmarked() == 0), "region below one page");
        m.mark(0, P); // must not write anywhere
        CHECK_MESSAGE(m.pages_covered() == 0, "mark on an empty map must do nothing");
        m.reset(0);
        m.mark(0, 1000 * P);
        CHECK_MESSAGE((m.pages_total() == 0 && m.pages_covered() == 0 && !m.marked(0)), "reset(0)");
    }
    { // exactly one page, and its neighbours stay clear
        CoverageMap m;
        m.reset(10 * P);
        m.mark(3 * P, P);
        CHECK_MESSAGE((m.pages_covered() == 1 && m.marked(3) && !m.marked(2) && !m.marked(4)), "one exact page");
        CHECK_MESSAGE(m.percent() == 10.0, "1 of 10 pages is 10 percent, got " << m.percent());
    }
    { // partial pages at either end are not marked
        CoverageMap m;
        m.reset(10 * P);
        m.mark(P + 1, P); // [4097, 8193): neither page 1 nor page 2 is complete
        CHECK_MESSAGE(m.pages_covered() == 0,
                      "a range inside two pages marks none, got " << (unsigned long long)m.pages_covered());
        m.mark(100, 3 * P);
        CHECK_MESSAGE((m.pages_covered() == 2 && m.marked(1) && m.marked(2) && !m.marked(0) && !m.marked(3)),
                      "unaligned start and end: covered=" << (unsigned long long)m.pages_covered());
        m.mark(5 * P, P - 1); // one byte short of a page
        CHECK_MESSAGE(!m.marked(5), "a page missing its last byte must stay unmarked");
        m.mark(5 * P + 1, P); // starts one byte late
        CHECK_MESSAGE((!m.marked(5) && !m.marked(6)), "a page missing its first byte must stay unmarked");
    }
    { // empty, out-of-range and wrapping ranges
        CoverageMap m;
        m.reset(10 * P);
        m.mark(2 * P, 0);
        m.mark(10 * P, P);
        m.mark((u64)1 << 40, P);
        m.mark(~(u64)0 - 5, 100); // offset + bytes wraps around
        CHECK_MESSAGE(m.pages_covered() == 0,
                      "empty / past-the-end ranges must mark nothing, got " << (unsigned long long)m.pages_covered());
        m.mark(8 * P, 100 * P); // reaches past the end: cut there
        CHECK_MESSAGE((m.pages_covered() == 2 && m.marked(8) && m.marked(9)),
                      "range past the end is cut at the region end");
        m.mark(0, ~(u64)0); // the whole address space
        CHECK_MESSAGE((m.pages_covered() == 10 && m.percent() == 100.0 && m.first_unmarked() == 10), "mark everything");
        m.reset(10 * P);
        CHECK_MESSAGE(m.pages_covered() == 0, "reset must clear every bit");
    }
    {
        CoverageMap m;
        m.reset(130 * P); // 3 words, the last holds 2 pages
        m.mark(60 * P, 10 * P);
        CHECK_MESSAGE(m.pages_covered() == 10,
                      "range across a word edge: covered=" << (unsigned long long)m.pages_covered());
        CHECK_MESSAGE((!m.marked(59) && m.marked(60) && m.marked(63) && m.marked(64) && m.marked(69) && !m.marked(70)),
                      "word-edge range has wrong bits");
        m.mark(128 * P, 2 * P);
        CHECK_MESSAGE((m.marked(128) && m.marked(129) && m.pages_covered() == 12), "last two pages");
        m.mark(0, 130 * P);
        CHECK_MESSAGE((m.pages_covered() == 130 && m.percent() == 100.0),
                      "every page of 130 marked once: " << (unsigned long long)m.pages_covered());
        m.mark(0, 130 * P); // again: still 130, never counted twice
        m.mark(60 * P, 10 * P);
        CHECK_MESSAGE(m.pages_covered() == 130,
                      "re-marking must be idempotent, got " << (unsigned long long)m.pages_covered());
    }
    { // first_unmarked
        CoverageMap m;
        m.reset(200 * P);
        CHECK_MESSAGE(m.first_unmarked() == 0, "empty map: first unmarked is page 0");
        m.mark(0, 77 * P);
        m.mark(78 * P, 122 * P);
        CHECK_MESSAGE((m.pages_covered() == 199 && m.first_unmarked() == 77),
                      "hole at page 77, got " << (unsigned long long)m.first_unmarked());
        CHECK_MESSAGE((m.first_unmarked(78) == 200 && m.first_unmarked(200) == 200 && m.first_unmarked(500) == 200),
                      "nothing unmarked after the hole");
        m.mark(77 * P, P);
        CHECK_MESSAGE((m.first_unmarked() == 200 && m.percent() == 100.0), "no hole left");
    }
    {
        CoverageMap m;
        const u64 n = 4096;
        m.reset(n * P);
        std::vector<std::thread> th;
        for (int t = 0; t < 4; t++)
            th.emplace_back([&m, t] {
                for (u64 p = (u64)t; p < n; p += 4) {
                    m.mark(p * P, P);
                    m.mark(p * P, 3 * P); // overlaps the next pages, which other threads set too
                }
            });
        for (auto& x : th)
            x.join();
        CHECK_MESSAGE((m.pages_covered() == n && m.percent() == 100.0 && m.first_unmarked() == n),
                      "threads: covered=" << (unsigned long long)m.pages_covered() << " of " << (unsigned long long)n);
    }
}

// for_pages_except: the maximal runs of pages that avoid the skipped ones.
TEST_CASE("coverage.pages_except") {
    auto runs = [](std::vector<u64> skip, u64 pages) {
        std::vector<std::pair<u64, u64>> r;
        for_pages_except(std::move(skip), pages, [&](u64 pg, u64 n) { r.push_back({pg, n}); });
        return r;
    };
    using V = std::vector<std::pair<u64, u64>>;
    CHECK_MESSAGE(runs({}, 10) == V({{0, 10}}), "no skipped page: one run");
    CHECK_MESSAGE(runs({}, 0).empty(), "no pages: no run");
    CHECK_MESSAGE(runs({3}, 10) == V({{0, 3}, {4, 6}}), "one skipped page in the middle");
    CHECK_MESSAGE((runs({0}, 4) == V({{1, 3}}) && runs({3}, 4) == V({{0, 3}})), "skipped page at either end");
    CHECK_MESSAGE(runs({7, 2, 2, 5}, 10) == V({{0, 2}, {3, 2}, {6, 1}, {8, 2}}), "unsorted, duplicated skips");
    CHECK_MESSAGE(runs({0, 1, 2, 3}, 4).empty(), "every page skipped: no run");
    CHECK_MESSAGE(runs({99, 5}, 8) == V({{0, 5}, {6, 2}}), "a page number past the end is ignored");
}

// The --coverage stop test must be exact and must never wrap (docs/fix-list.md #2).
TEST_CASE("coverage.coverage_target") {
    // The bug: --coverage 281474976710656 on a 256 MB region (65536 pages) wrapped pct * total to 0, so the
    // old covered * 100 >= pct * total stopped the run at 0 % covered.
    const u64 huge = 281474976710656ull; // 2^48
    CHECK_MESSAGE(!coverage_target_reached(0, 65536, huge), "a huge target must not be reached at 0 pages");
    CHECK_MESSAGE(!coverage_target_reached(65536, 65536, huge),
                  "a target above 100 % is never reached, even with every page");
    CHECK_MESSAGE(!coverage_target_reached(~0ull, ~0ull, ~0ull), "the largest inputs must not wrap to 'reached'");
    CHECK_MESSAGE(!coverage_target_reached(65536, 65536, 101), "101 % is not reachable");
    // 0 = no target; an empty map has nothing to cover
    CHECK_MESSAGE((!coverage_target_reached(65536, 65536, 0) && !coverage_target_reached(0, 0, 50)),
                  "pct 0 / empty map");
    // 100 % needs every page, and one page short is not enough (also for a region near the top of the range)
    CHECK_MESSAGE((coverage_target_reached(65536, 65536, 100) && !coverage_target_reached(65535, 65536, 100)),
                  "100 % edge");
    const u64 big = 1ull << 60;
    CHECK_MESSAGE((coverage_target_reached(big, big, 100) && !coverage_target_reached(big - 1, big, 100)),
                  "100 % of a 2^60-page map: no wrap");
    CHECK_MESSAGE((coverage_target_reached(big / 2, big, 50) && !coverage_target_reached(big / 2 - 1, big, 50)),
                  "50 % of a 2^60-page map: no wrap");
    // rounding: the target is "at least pct percent", so a fraction of a page rounds up (1001 * 50 / 100 = 500.5)
    CHECK_MESSAGE((!coverage_target_reached(500, 1001, 50) && coverage_target_reached(501, 1001, 50)), "rounds up");
    // every small case against the plain definition covered * 100 >= pct * total (no overflow at these sizes)
    int bad = 0;
    for (u64 total = 0; total <= 250; total++)
        for (u64 pct = 0; pct <= 100; pct++)
            for (u64 covered = 0; covered <= total; covered++) {
                const bool want = pct && total && covered * 100 >= pct * total;
                if (coverage_target_reached(covered, total, pct) != want)
                    bad++;
            }
    CHECK_MESSAGE(bad == 0, "" << bad << " disagreements with covered * 100 >= pct * total on small maps");
}

// E2b: the algos mark the pages they really verified in Run::cover.
// The coverage texts of the console / log and the GUI (E2e): one decimal, rounded down, exact wording.
TEST_CASE("coverage.coverage_text") {
    CHECK_MESSAGE(percent_text(0, 0) == "0.0", "empty map: " << percent_text(0, 0).c_str());
    CHECK_MESSAGE((percent_text(0, 512) == "0.0" && percent_text(512, 512) == "100.0"),
                  "ends: " << percent_text(0, 512).c_str() << " " << percent_text(512, 512).c_str());
    CHECK_MESSAGE((percent_text(1, 3) == "33.3" && percent_text(2, 3) == "66.6"),
                  "rounds down: " << percent_text(1, 3).c_str() << " " << percent_text(2, 3).c_str());
    CHECK_MESSAGE(percent_text(16383, 16384) == "99.9",
                  "one page short of the whole region is not 100.0: " << percent_text(16383, 16384).c_str());
    CHECK_MESSAGE(percent_text(1, 1000000) == "0.0", "a sliver is 0.0: " << percent_text(1, 1000000).c_str());
    CHECK_MESSAGE(percent_text(1ull << 36, 1ull << 36) == "100.0", "64-bit sizes do not overflow");
    CHECK_MESSAGE(covered_text(512, 512, 3.0) == "covered 100.0% of 512 pages (3.0 passes)",
                  "wording: " << covered_text(512, 512, 3.0).c_str());
    CHECK_MESSAGE(covered_text(10240, 16384, 0.25) == "covered 62.5% of 16384 pages (0.2 passes)",
                  "wording 2: " << covered_text(10240, 16384, 0.25).c_str());
    CHECK_MESSAGE(covered_text(0, 0, 0.0) == "covered 0.0% of 0 pages (0.0 passes)",
                  "empty: " << covered_text(0, 0, 0.0).c_str());
}

TEST_CASE("coverage.coverage_hooks") {
    struct Out {
        u64 covered, total;
        int rc;
    };
    auto go = [](const char* filter, u64 mb, bool stopInVerify) {
        Settings st;
        st.megabytes = mb;
        st.threads = 2;
        st.largePages = false;
        st.allowUnlocked = true; // these runs test the engine, not the machine's memlock limit
        st.filter = filter;
        st.loops = 1;
        st.testSeconds = 1;
        st.seedSet = true;
        st.seed = 7;
        Logger lg;
        lg.sink = [](const std::string&) {
        };
        Run R(lg);
        std::atomic<bool> done{false};
        std::thread watcher;
        if (stopInVerify)
            watcher = std::thread([&] {
                while (!done && R.status().vtotal == 0)
                    std::this_thread::sleep_for(std::chrono::microseconds(50));
                R.stop = true;
            });
        int rc = run_suite(st, R);
        done = true;
        if (watcher.joinable())
            watcher.join();
        return Out{R.cover.pages_covered(), R.cover.pages_total(), rc};
    };
    const struct {
        const char* name;
        const char* filter;
    } algos[] = {{"fill", "solid and checker"}, {"fill cross", "cross-core verify"}, {"march", "address-in-address"},
                 {"evolve", "evolving data"},   {"rwstorm", "storm, hash data"},     {"copy", "bulk copy"}};
    for (const auto& a : algos) {
        // Same exclusion as tools/selftest.sh, on purpose and not a suppression: the read/write storm races by design
        // (the writer rewrites identical data while its partner verifies it), so TSan always reports it.
        if constexpr (kBuiltWithTsan) { // a constant: `if constexpr` keeps MSVC C4127 quiet
            if (std::strcmp(a.name, "rwstorm") == 0) {
                printf("  SKIP  coverage hooks: %s (races by design, see tools/selftest.sh)\n", a.name);
                continue;
            }
        }
        Out c = go(a.filter, 8, false);
        CHECK_MESSAGE((c.rc == 0 && c.total == (8ull << 20) / kPageBytes && c.covered == c.total),
                      "" << a.name << ": a clean run must cover every page, got " << (unsigned long long)c.covered
                         << " of " << (unsigned long long)c.total << " (rc " << c.rc << ")");
        Out s = go(a.filter, 256, true);
        CHECK_MESSAGE((s.total == (256ull << 20) / kPageBytes && s.covered < s.total),
                      "" << a.name << ": a run stopped in its first verify must not cover every page, got "
                         << (unsigned long long)s.covered << " of " << (unsigned long long)s.total);
    }
    // Algos that are called directly on a hand-made region, so a test can set keys the suite does not
    auto direct = [](void (*algo)(Run&, const Params&), std::map<std::string, std::string> keys, int stopMode,
                     u64 mb = 8) {
        DirectRun d = run_direct(algo, std::move(keys), stopMode, mb);
        return Out{d.covered, d.total, d.allocated ? 0 : -1};
    };
    {
        // 65536 lines per chunk are not a multiple of 12
        Out c = direct(algo_chase, {{"mlp", "12"}, {"seeds", "1"}}, 0);
        CHECK_MESSAGE((c.total == 2048 && c.covered < c.total && c.covered >= c.total - 8),
                      "chase mlp=12: pages holding an unvisited line must stay unmarked, got "
                          << (unsigned long long)c.covered << " of " << (unsigned long long)c.total);
        Out k = direct(algo_chase, {{"mlp", "8"}, {"seeds", "1"}}, 0);
        CHECK_MESSAGE(k.covered == k.total, "chase mlp=8 visits every line, got " << (unsigned long long)k.covered
                                                                                  << " of "
                                                                                  << (unsigned long long)k.total);
        Out z = direct(algo_chase, {{"mlp", "12"}}, 1);
        CHECK_MESSAGE(z.covered == 0, "chase with stop set marked " << (unsigned long long)z.covered << " pages");
        Out m = direct(algo_chase, {{"mlp", "12"}, {"seeds", "1"}}, 2, 256);
        CHECK_MESSAGE((m.total == 65536 && m.covered < m.total / 2), "chase stopped mid-chain marked "
                                                                         << (unsigned long long)m.covered << " of "
                                                                         << (unsigned long long)m.total << " pages");
    }
    {
        Out c = direct(algo_hammer, {{"rounds", "1"}, {"acts", "1000"}}, 0);
        CHECK_MESSAGE((c.total == 2048 && c.covered == c.total), "hammer: the victim check must cover every page, got "
                                                                     << (unsigned long long)c.covered << " of "
                                                                     << (unsigned long long)c.total);
        Out z = direct(algo_hammer, {{"rounds", "1"}, {"acts", "1000"}}, 1);
        CHECK_MESSAGE(z.covered == 0, "hammer with stop set marked " << (unsigned long long)z.covered << " pages");
        Out m = direct(algo_hammer, {{"rounds", "1"}, {"acts", "1000"}}, 2, 256);
        CHECK_MESSAGE((m.total == 65536 && m.covered < m.total / 2), "hammer stopped mid-verify marked "
                                                                         << (unsigned long long)m.covered << " of "
                                                                         << (unsigned long long)m.total << " pages");
    }
    {
        Out c = direct(algo_pagemix, {{"seconds", "0"}}, 0);
        CHECK_MESSAGE((c.total == 2048 && c.covered == c.total), "pagemix final verify must cover every page, got "
                                                                     << (unsigned long long)c.covered << " of "
                                                                     << (unsigned long long)c.total);
        Out m = direct(algo_pagemix, {{"seconds", "0"}}, 2, 256);
        CHECK_MESSAGE((m.total == 65536 && m.covered < m.total / 2), "pagemix stopped mid-final-verify marked "
                                                                         << (unsigned long long)m.covered << " of "
                                                                         << (unsigned long long)m.total << " pages");
    }
    { // coherency and probe compare no data pages
        Out c = direct(algo_coherency, {{"seconds", "1"}}, 0);
        CHECK_MESSAGE(c.covered == 0, "coherency marked " << (unsigned long long)c.covered << " pages");
    }
}
