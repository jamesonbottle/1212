#pragma once
// run.h - Run (the state of one run and the algo-facing API). Run::parallel is defined in run_parallel.h and the
// loop helpers (for_jobs, walk_n, walk, walk_pages) are in run_loops.h; both include this file. The data model is
// in run_data.h, the error-line logic in line_diff.h, the status-line text in run_status.h.
#include <algorithm>
#include <atomic>
#include <exception>
#include <barrier>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <mutex>
#include <string>
#include <thread>
#include <type_traits>
#include <vector>
#include "engine/coverage.h"
#include "engine/line_diff.h"
#include "engine/log.h"
#include "engine/order.h"
#include "engine/params.h"
#include "engine/platform.h"
#include "engine/run_data.h"
#include "engine/run_status.h"
#include "engine/seed.h"
#include "engine/types.h"

namespace ddr5 {

// Debug check of the barrier protocol (see "Barrier protocol" above struct Run).
#if !defined(DDR5_CHECK_SYNC) && !defined(NDEBUG)
#define DDR5_CHECK_SYNC 1
#endif
#ifdef DDR5_CHECK_SYNC
inline thread_local u64 t_syncs = 0;
#endif

// Index of the first worker whose sync() count differs from worker 0's, or -1 if all are equal
inline int sync_count_mismatch(const std::vector<u64>& counts) {
    for (size_t i = 1; i < counts.size(); i++)
        if (counts[i] != counts[0])
            return (int)i;
    return -1;
}

struct Run;
struct Settings;
int run_suite(const Settings& s, Run& R);

// The state of one run of the suite, in three parts: - the algo-facing part (public, first)
struct Run {
    // algo-facing: data (read-only for the algos)
    const Logger& log;
    explicit Run(const Logger& l) : log(l) {}
    Run(const Run&) = delete;
    Run& operator=(const Run&) = delete;
    u64 salt = 0;
    Rng rng = Rng::Default; // hash mixer chosen in Settings; see mix64()
    Layout layout;
    // Which pages of the region a finished verify has covered (coverage.h).
    CoverageMap cover;
    std::string testName; // the running test; also the key into winctr
    std::map<std::string, u64> winctr;
    // The first window counter of a test that has `njobs` jobs: job ji uses counter base + ji (see view()), and
    // the next call for the same test continues after them, so a repeated test moves on to the next windows.
    u64 claim_windows(u64 njobs) {
        const u64 base = winctr[testName];
        winctr[testName] += njobs;
        return base;
    }
    std::atomic<bool> stop{false};
    // algo-facing: methods call once per verified 64B line
    void vtick() {
        if (++t_vcount >= kTickLines)
            vflush();
    }
    // Records that `lines` lines starting at `base`
    void mark_verified(const u8* base, u64 lines) { cover.mark((u64)(base - layout.region), lines * kLineBytes); }
    void sync() {
#ifdef DDR5_CHECK_SYNC
        t_syncs++;
#endif
        bar->arrive_and_wait();
    }
    // How many error blocks report() writes (0 = unlimited); run_suite sets it from --max-log, tests call it directly.
    void set_max_log(u64 n) { cfg.maxLog = n; }
    void set_label(const std::string& s) {
        std::lock_guard<std::mutex> l(errors.mu);
        label = s;
    }
    void tick() { progress.done.fetch_add(kTickLines * kLineBytes, std::memory_order_relaxed); }
    void add_done(u64 bytes) { progress.done.fetch_add(bytes, std::memory_order_relaxed); } // bytes moved, for GB/s
    // Window `ctr` of the thread's chunk.
    View view(int tid, u64 wl, u64 ctr) const {
        const Chunk& c = layout.chunks[(size_t)tid];
        if (!wl || wl >= c.lines)
            return {c.base, c.g, c.lines};
        u64 nw = (c.lines + wl - 1) / wl, s = (ctr % nw) * wl;
        if (s + wl > c.lines)
            s = c.lines - wl;
        return {c.base + s * kLineBytes, c.g + s, wl};
    }
    // A window of the same size that never overlaps view(tid, wl, ctr): where the disturb traffic goes.
    View dview(int tid, u64 wl, u64 ctr) const {
        const Chunk& c = layout.chunks[(size_t)tid];
        View v = view(tid, wl, ctr);
        u64 sv = (u64)(v.base - c.base) / kLineBytes, sd = sv + wl;
        if (sd + wl > c.lines)
            sd = sv >= wl ? sv - wl : sv + wl;
        return {c.base + sd * kLineBytes, c.g + sd, wl};
    }
    u64 window_lines(const Params& P) const {
        u64 mb = P.num("window_mb", 0);
        if (!mb)
            return 0;
        u64 wl = (mb << 20) / kLineBytes / (u64)layout.T;
        wl = wl / kWindowGranuleLines * kWindowGranuleLines;
        return std::max<u64>(wl, kWindowGranuleLines);
    }
    void sleep_ms(u64 ms) {
        double end = plat::now() + (double)ms / 1000.0;
        while (plat::now() < end && !stop.load())
            std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }
    template <class F>
    void parallel(F fn);
    void report(int tid, const u8* addr, const Line& e, const Line& a, const char* phase, bool reread = true);
    // Appends to errors.logf (CLI; no-op without one) and flushes.
    void write_error_log(const std::string& text);

    // front-end: follow a run from another thread
    struct Status {
        double tStart;
        u64 regionBytes; // size of the tested region; 0 before it is allocated
        u64 vtotal;
        u64 pagesCovered;
        u64 pagesTotal;    // whole pages in the region; 0 before it is allocated
        u64 errors;        // bad lines so far
        std::string label; // the running test
        bool locked;       // the region is locked into RAM; false before it is allocated
        bool largePages;   // the region uses large pages; false before it is allocated
    };
    Status status() const {
        Status s{progress.tStart.load(std::memory_order_acquire),
                 layout.regionBytes.load(std::memory_order_acquire),
                 progress.vtotal.load(),
                 0,
                 0,
                 errors.errTotal.load(),
                 {},
                 false,
                 false};
        if (s.regionBytes) {
            s.locked = layout.locked.load(std::memory_order_relaxed);
            s.largePages = layout.largePages.load(std::memory_order_relaxed);
            s.pagesCovered = cover.pages_covered();
            s.pagesTotal = cover.pages_total();
        }
        std::lock_guard<std::mutex> l(errors.mu);
        s.label = label;
        return s;
    }
    u64 error_count() const { return errors.errTotal.load(); }

    // run owner (run_suite): set the run up, bracket every test, tear down
    void configure(const Cfg& c, u64 stopCoverage, double stopSeconds);
    bool open_log(const std::string& path); // false: the file cannot be opened
    void close_log();
    void start_clock(double t0) { progress.tStart.store(t0, std::memory_order_release); }
    void begin_test(const std::string& name); // resets the per-test statistics and counters
    u64 test_errors() const { return st.lines.load(); }
    void add_test_to_total(); // after a failed test: its lines, bits and address-bit counts join the run's

    // read-only views for the reports
    const Stats& test_stats() const { return st; }   // this test's error statistics
    const Stats& run_stats() const { return total; } // the whole run's
    const Progress& progress_view() const { return progress; }
    const ErrorSink& errors_view() const { return errors; }

  private:
    // The steps of report() (run.cpp): count the bad line in the statistics, count what a re-read showed,
    // then write the finished text to the console and the log.
    u64 count_error(const LineDiff& d, u64 off, double tnow); // returns the number of bad lines of this test
    void count_reread(Reread r);
    void publish_error(const std::string& text);
    void vflush() {
        u64 c = t_vcount;
        t_vcount = 0;
        if (c) {
            progress.vbytes.fetch_add(c * kLineBytes, std::memory_order_relaxed);
            progress.vtotal.fetch_add(c * kLineBytes, std::memory_order_relaxed);
        }
    }

    Cfg cfg;
    Progress progress;
    ErrorSink errors;
    Stats st, total; // this test's / the whole run's error statistics
    std::barrier<>* bar = nullptr;
    std::atomic<bool> aborted{false};
    bool pinWarned = false;
    std::string label;
};
static_assert(!std::is_copy_constructible_v<Run> && !std::is_copy_assignable_v<Run> &&
                  !std::is_move_constructible_v<Run> && !std::is_move_assignable_v<Run>,
              "Run is shared by address between the workers, the barrier and the front-end");

} // namespace ddr5
