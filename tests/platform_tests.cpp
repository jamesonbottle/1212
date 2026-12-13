// platform_tests.cpp - unit tests for the platform module.
#include "test_harness.h"
#include <atomic>
#include <cstring>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#endif
#include "engine/platform.h"

// Locking the region in slices (B1, platform.h).
TEST_CASE("platform.lock_slices") {
    using plat::lock_in_slices;
    using plat::LockProgress;
    struct Call {
        u64 off, n;
    };
    // (bytes, slice): exact multiple, short last slice, smaller than one slice, one byte
    const u64 cases[][2] = {{1200, 300}, {1000, 300}, {100, 300}, {1, 1}, {1000, 0}, {0, 300}};
    for (const auto& c : cases) {
        const u64 bytes = c[0], slice = c[1] ? c[1] : c[0];
        std::vector<u8> mem(bytes + 1);
        std::vector<Call> calls;
        const LockProgress r = lock_in_slices(mem.data(), bytes, nullptr, c[1], [&](u8* p, u64 n) {
            calls.push_back({(u64)(p - mem.data()), n});
            return true;
        });
        u64 next = 0;
        bool tiled = true;
        for (const Call& k : calls) {
            tiled = tiled && k.off == next && k.n >= 1 && k.n <= slice;
            next += k.n;
        }
        const u64 want = bytes ? (bytes + slice - 1) / slice : 0;
        CHECK_MESSAGE((tiled && next == bytes && calls.size() == want && r.done == bytes && !r.failed && !r.stopped),
                      "bytes=" << (unsigned long long)bytes << " slice=" << (unsigned long long)c[1] << ": "
                               << calls.size() << " calls (want " << (unsigned long long)want << "), covered "
                               << (unsigned long long)next << ", done " << (unsigned long long)r.done
                               << ", tiled=" << (int)tiled);
    }
    std::vector<u8> mem(1000);
    {
        std::atomic<bool> stop{false};
        int calls = 0;
        const LockProgress r = lock_in_slices(mem.data(), 1000, &stop, 300, [&](u8*, u64) {
            if (++calls == 2)
                stop = true;
            return true;
        });
        CHECK_MESSAGE((calls == 2 && r.done == 600 && r.stopped && !r.failed),
                      "stop in slice 2: " << calls << " calls, done " << (unsigned long long)r.done
                                          << ", stopped=" << (int)r.stopped);
    }
    { // Stop already raised: nothing is locked
        std::atomic<bool> stop{true};
        int calls = 0;
        const LockProgress r = lock_in_slices(mem.data(), 1000, &stop, 300, [&](u8*, u64) {
            calls++;
            return true;
        });
        CHECK_MESSAGE((calls == 0 && r.done == 0 && r.stopped && !r.failed),
                      "stop before the first slice: " << calls << " calls");
    }
    {
        std::atomic<bool> stop{false};
        const LockProgress r = lock_in_slices(mem.data(), 1000, &stop, 250, [&](u8* p, u64) {
            if (p == mem.data() + 750)
                stop = true;
            return true;
        });
        CHECK_MESSAGE((r.done == 1000 && !r.stopped && !r.failed),
                      "stop in the last slice: done " << (unsigned long long)r.done << ", stopped=" << (int)r.stopped);
    }
    {
        int calls = 0;
        const LockProgress r = lock_in_slices(mem.data(), 1000, nullptr, 300, [&](u8*, u64) { return ++calls != 3; });
        CHECK_MESSAGE((calls == 3 && r.done == 600 && r.failed && !r.stopped),
                      "failure in slice 3: " << calls << " calls, done " << (unsigned long long)r.done);
    }
    const u64 bytes = 16ull << 20;
    {
        std::atomic<bool> stop{true};
        bool got = true, locked = true;
        std::string note;
        void* p = plat::alloc(bytes, false, got, locked, note, &stop);
        CHECK_MESSAGE((p != nullptr && !got && !locked && note.find("stopped") != std::string::npos),
                      "alloc with stop raised: p=" << static_cast<const void*>(p) << " got=" << (int)got
                                                   << " locked=" << (int)locked << " note='" << note.c_str() << "'");
        if (p) {
            memset(p, 0xA5, bytes);
            plat::release(p, bytes);
        }
    }
    {
        std::atomic<bool> stop{false};
        bool got = true, locked = false;
        std::string note;
        void* p = plat::alloc(bytes, false, got, locked, note, &stop);
        CHECK_MESSAGE((p != nullptr && !got && (locked || !note.empty()) && note.find("stopped") == std::string::npos),
                      "alloc without stop: p=" << static_cast<const void*>(p) << " got=" << (int)got
                                               << " locked=" << (int)locked << " note='" << note.c_str() << "'");
        if (p) {
            memset(p, 0x5A, bytes);
            plat::release(p, bytes);
        }
    }
}

TEST_CASE("platform.keep_awake") {
#ifdef _WIN32
    CHECK_MESSAGE(plat::keep_awake(true) == plat::KeepAwake::On, "keep_awake(true) must be accepted by the OS");
    // SetThreadExecutionState returns the state that was in force before the call
    EXECUTION_STATE st = SetThreadExecutionState(ES_CONTINUOUS | ES_SYSTEM_REQUIRED);
    CHECK_MESSAGE((st & ES_SYSTEM_REQUIRED) != 0,
                  "ES_SYSTEM_REQUIRED must be set after keep_awake(true) (state 0x" << hex((unsigned long)st) << ")");
    plat::keep_awake(false);
    st = SetThreadExecutionState(ES_CONTINUOUS); // probe: looks at the cleared state and leaves it cleared
    CHECK_MESSAGE((st & ES_SYSTEM_REQUIRED) == 0,
                  "ES_SYSTEM_REQUIRED must be gone after keep_awake(false) (state 0x" << hex((unsigned long)st) << ")");
#else
    CHECK_MESSAGE(plat::keep_awake(true) == plat::KeepAwake::NotSupported, "POSIX has nothing to keep awake");
    plat::keep_awake(false);
#endif
}
