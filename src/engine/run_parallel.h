#pragma once
// run_parallel.h - Run::parallel: starts the workers, the barrier, and the exception and pinning handling around them.
// Include it where R.parallel is called; run.h only declares it.
#include <atomic>
#include <barrier>
#include <exception>
#include <mutex>
#include <thread>
#include "engine/run.h"

namespace ddr5 {

template <class F>
void Run::parallel(F fn) {
    std::barrier<> b(layout.T);
    bar = &b;
    std::atomic<int> running{layout.T};
    std::atomic<int> unpinned{0}; // workers whose plat::pin() failed
    // Nothing that goes wrong in here may reach std::terminate (a joinable std::thread that is destroyed
    std::exception_ptr failure;
    std::mutex failMu;
    auto fail = [&] { // call only from a catch block
        {
            std::lock_guard<std::mutex> l(failMu);
            if (!failure)
                failure = std::current_exception();
        }
        aborted = true;
        stop = true;
    };
#ifdef DDR5_CHECK_SYNC
    std::vector<u64> syncs((size_t)layout.T, 0);
#endif
    std::vector<std::thread> th;
    int started = 0;
    try {
        th.reserve((size_t)layout.T);
        for (int t = 0; t < layout.T; t++) {
            th.emplace_back([&, t] {
#ifdef DDR5_CHECK_SYNC
                t_syncs = 0;
#endif
                try {
                    if (!plat::pin(t))
                        unpinned++;
                    fn(t);
                } catch (...) {
                    fail();
                }
#ifdef DDR5_CHECK_SYNC
                syncs[(size_t)t] = t_syncs;
#endif
                vflush();
                b.arrive_and_drop();
                running--;
            });
            started++;
        }
    } catch (...) {
        fail();
        for (int k = started; k < layout.T; k++) {
            b.arrive_and_drop();
            running--;
        }
    }
    double t0 = plat::now(), tl = t0, hb = t0;
    u64 dl = progress.done.load();
    try {
        while (running.load() > 0) {
            std::this_thread::sleep_for(std::chrono::milliseconds(250));
            double t = plat::now();
            if (!stop.load() && layout.regionBytes) { // user-set stop criteria: coverage target or time limit
                // coverage = pages of the region that a finished verify has covered (coverage.h), not bytes verified.
                const u64 pgTotal = cover.pages_total();
                if (coverage_target_reached(cover.pages_covered(), pgTotal, progress.stopCoverage)) {
                    progress.stopReason = "coverage target reached";
                    stop = true;
                } else if (progress.stopSeconds > 0 && progress.tStart > 0 &&
                           t - progress.tStart >= progress.stopSeconds) {
                    progress.stopReason = "time limit reached";
                    stop = true;
                }
            }
            if (t - tl >= 0.5) {
                u64 d = progress.done.load();
                double rate = (double)(d - dl) / (t - tl) / 1e9;
                tl = t;
                dl = d;
                std::string lab;
                {
                    std::lock_guard<std::mutex> l(errors.mu);
                    lab = label;
                }
                const std::string buf =
                    status_line(t - t0, lab, rate,
                                layout.regionBytes ? percent_text(cover.pages_covered(), cover.pages_total()) : "0.0",
                                errors.errTotal.load(), // run total: st is reset for every test
                                st.lines.load());
                if (log.console && log.tty) {
                    printf("\r%-*.*s", kStatusWidth, kStatusWidth, buf.c_str());
                    fflush(stdout);
                } else if (log.console && t - hb >= 30.0) {
                    hb = t;
                    printf("%s\n", buf.c_str());
                    fflush(stdout);
                }
            }
        }
    } catch (...) {
        fail();
    }
    for (auto& x : th)
        x.join();
    bar = nullptr;
#ifdef DDR5_CHECK_SYNC
    // Rule 1 of the barrier protocol.
    if (!failure && !stop.load()) {
        int bad = sync_count_mismatch(syncs);
        if (bad >= 0) {
            fprintf(stderr,
                    "internal error: barrier protocol violated in '%s': worker %d made %llu sync() calls, worker 0 "
                    "made %llu\n",
                    testName.c_str(), bad, (unsigned long long)syncs[(size_t)bad], (unsigned long long)syncs[0]);
            fflush(stderr);
            std::abort();
        }
    }
#endif
    log.print_clear();
    if (unpinned.load() > 0 && !pinWarned) { // all workers are joined here, so logging needs no lock
        pinWarned = true;
        log.emitf("warning: %d of %d threads could not be pinned to a CPU, so the OS may move them between cores "
                  "(the results are still valid)\n",
                  unpinned.load(), layout.T);
    }
    if (failure)
        std::rethrow_exception(failure);
}

} // namespace ddr5
