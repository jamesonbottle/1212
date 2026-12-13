// start_guard_tests.cpp - unit tests for the start guard module.
#include "test_harness.h"
#include <atomic>
#include <memory>
#include <new>
#include <stdexcept>
#include <system_error>
#include <thread>
#include "gui/start_guard.h"

// try_start (GUI start_run, F2): a throwing step (no memory for the Run
TEST_CASE("start_guard.start_guard") {
    std::string why = "stale";
    int ran = 0;
    CHECK_MESSAGE((try_start([&] { ran++; }, why) && ran == 1 && why.empty()),
                  "a step that works must return true, run exactly once and leave `why` empty (got '" << why.c_str()
                                                                                                      << "')");
    CHECK_MESSAGE(
        (!try_start(
             [] { throw std::system_error(std::make_error_code(std::errc::resource_unavailable_try_again), "thread"); },
             why) &&
         why.find("thread") != std::string::npos),
        "a refused thread (std::system_error) must return false with its text in `why` (got '" << why.c_str() << "')");
    CHECK_MESSAGE((!try_start([] { throw std::bad_alloc(); }, why) && !why.empty()),
                  "bad_alloc must return false with a non-empty reason");
    CHECK_MESSAGE((!try_start([] { throw 42; }, why) && why == "unknown error"),
                  "a non-std exception must return false with 'unknown error' (got '" << why.c_str() << "')");
    struct Silent : std::exception {
        const char* what() const noexcept override { return ""; }
    };
    CHECK_MESSAGE((!try_start([] { throw Silent(); }, why) && why == "unknown error"),
                  "an exception with an empty text must still give a reason (got '" << why.c_str() << "')");
    CHECK_MESSAGE((try_start([] {}, why) && why.empty()), "`why` must be cleared by a later successful start");
    {
        std::unique_ptr<int> run, committed;
        std::thread worker;
        const bool ok = try_start(
            [&] {
                run = std::make_unique<int>(7);
                worker = std::thread([] {});
                throw std::runtime_error("second step failed");
            },
            why);
        if (ok)
            committed = std::move(run);
        CHECK_MESSAGE((!ok && !committed && why == "second step failed"),
                      "a failed start must not commit anything (got '" << why.c_str() << "')");
        if (worker.joinable())
            worker.join();
    }
    { // success: what the step built is usable afterwards
        std::unique_ptr<int> run;
        std::thread worker;
        std::atomic<int> seen{0};
        const bool ok = try_start(
            [&] {
                run = std::make_unique<int>(7);
                const int* r = run.get();
                worker = std::thread([&seen, r] { seen = *r; });
            },
            why);
        CHECK_MESSAGE((ok && worker.joinable()),
                      "a successful start must leave a joinable worker in the caller's local");
        if (worker.joinable())
            worker.join();
        CHECK_MESSAGE(seen == 7, "the worker must have run on the Run built by the step (saw " << seen.load() << ")");
    }
}
