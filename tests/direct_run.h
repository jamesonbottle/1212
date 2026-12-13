#pragma once
// DirectRun: runs one algo function on a small region with a given option set, for the tests of algos and coverage.
#include <atomic>
#include <chrono>
#include <cstring>
#include <map>
#include <mutex>
#include <string>
#include <thread>
#include "test_harness.h"
#include "engine/platform.h"
#include "engine/run.h"

// An algo called straight on a hand-made, zero-filled region of `mb` MB split into two chunks, with keys the
// caller sets (the built-in suite cannot set them). stopMode: 0 = none, 1 = Stop set before the start, 2 = Stop at
// the first verified byte, 3 = Stop `stopAfterMs` ms after the start.
struct DirectRun {
    u64 covered = 0, total = 0, errors = 0;
    bool allocated = false;
    bool untouched = false; // the whole region is still zero afterwards
    double seconds = 0;
    std::string log; // everything the algo printed
};

inline DirectRun run_direct(void (*algo)(Run&, const Params&), std::map<std::string, std::string> keys, int stopMode,
                            u64 mb = 8, int stopAfterMs = 0) {
    DirectRun o;
    std::mutex logMu;
    Logger lg;
    lg.sink = [&](const std::string& s) {
        std::lock_guard<std::mutex> l(logMu);
        o.log += s;
    };
    Run R(lg);
    const int T = 2;
    const u64 total = mb << 20, per = total / T;
    bool got = false, locked = false;
    std::string note;
    u8* mem = (u8*)plat::alloc(total, false, got, locked, note);
    if (!mem) {
        CHECK_MESSAGE(false, "could not allocate the test region");
        return o;
    }
    o.allocated = true;
    std::memset(mem, 0, total);
    R.layout.T = T;
    R.layout.region = mem;
    for (int t = 0; t < T; t++)
        R.layout.chunks.push_back({mem + (u64)t * per, per / kLineBytes, (u64)t * (per / kLineBytes)});
    R.cover.reset(total);
    R.layout.regionBytes.store(total, std::memory_order_release);
    R.testName = "direct";
    Params P;
    P.m = std::move(keys);
    if (stopMode == 1)
        R.stop = true; // before the start: nothing may be marked
    std::atomic<bool> fin{false};
    std::thread watcher;
    if (stopMode == 2)
        watcher = std::thread([&] {
            while (!fin && R.status().vtotal == 0)
                std::this_thread::sleep_for(std::chrono::microseconds(50));
            R.stop = true;
        });
    if (stopMode == 3)
        watcher = std::thread([&] {
            const double end = plat::now() + stopAfterMs / 1000.0;
            while (!fin && plat::now() < end)
                std::this_thread::sleep_for(std::chrono::milliseconds(5));
            R.stop = true;
        });
    const double t0 = plat::now();
    algo(R, P);
    o.seconds = plat::now() - t0;
    fin = true;
    if (watcher.joinable())
        watcher.join();
    o.covered = R.cover.pages_covered();
    o.total = R.cover.pages_total();
    o.errors = R.error_count();
    o.untouched = true;
    for (u64 i = 0; i < total && o.untouched; i += sizeof(u64)) {
        u64 w;
        std::memcpy(&w, mem + i, sizeof w);
        o.untouched = (w == 0);
    }
    plat::release(mem, total);
    return o;
}
