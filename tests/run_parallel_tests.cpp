// run_parallel_tests.cpp - unit tests for Run::parallel (exceptions in workers and in run_suite, barrier protocol).
#include "test_harness.h"
#include <atomic>
#include <chrono>
#include <stdexcept>
#include <thread>
#include "engine/run_parallel.h"
#include "engine/suite.h"

// Exceptions: nothing that goes wrong in a worker or in run_suite's own code may end
static void test_exceptions() {
    Logger lg;
    lg.sink = [](const std::string&) {
    };
    {
        Run R(lg);
        R.layout.T = 3;
        std::atomic<int> finished{0};
        bool caught = false;
        std::string what;
        try {
            R.parallel([&](int tid) {
                if (tid == 1)
                    throw std::runtime_error("boom 1");
                finished++;
            });
        } catch (const std::exception& e) {
            caught = true;
            what = e.what();
        }
        CHECK(caught && what == "boom 1", "parallel() must rethrow the worker's exception, got '%s'", what.c_str());
        CHECK(finished == 2, "the other workers must finish, %d did", finished.load());
        CHECK(R.stop.load(), "a failed worker must stop the run");
    }
    {
        Run R(lg);
        R.layout.T = 2;
        std::atomic<int> passed{0};
        bool caught = false;
        try {
            R.parallel([&](int tid) {
                if (tid == 1) {
                    std::this_thread::sleep_for(std::chrono::milliseconds(100)); // tid 0 is in sync() by now
                    throw std::runtime_error("boom 2");
                }
                R.sync();
                passed++;
            });
        } catch (const std::exception&) {
            caught = true;
        }
        CHECK(caught && passed == 1, "a thrower must release a worker waiting at the barrier (caught %d, passed %d)",
              (int)caught, passed.load());
    }
    {
        Settings st;
        st.megabytes = 8;
        st.threads = 2;
        st.largePages = false;
        st.allowUnlocked = true; // these runs test the engine, not the machine's memlock limit
        st.stressFpu = true;
        st.filter = "Bulk copy";
        st.loops = 1;
        std::string text;
        bool thrown = false;
        Logger sink;
        sink.sink = [&](const std::string& t) {
            if (!thrown && t.find("[loop") != std::string::npos) {
                thrown = true;
                throw std::runtime_error("boom 3"); // thrown from inside run_suite, after the allocation
            }
            text += t;
        };
        Run R(sink);
        int rc = run_suite(st, R);
        CHECK(thrown, "the test hook never fired");
        CHECK(rc == 3, "an exception inside run_suite must give exit code 3, got %d", rc);
        CHECK(text.find("internal error: boom 3") != std::string::npos, "the exception must be logged");
        CHECK(R.layout.region == nullptr, "the region must be released on the exception path");
    }
}

// Barrier protocol (G1, see run.h): the helper that compares the workers' sync() counts
static void test_sync_protocol() {
    CHECK(sync_count_mismatch({}) == -1 && sync_count_mismatch({7}) == -1 && sync_count_mismatch({3, 3, 3}) == -1,
          "equal counts (or no workers) are no mismatch");
    CHECK(sync_count_mismatch({3, 3, 4}) == 2 && sync_count_mismatch({3, 2, 3}) == 1 &&
              sync_count_mismatch({0, 1}) == 1,
          "the first worker that differs from worker 0 is reported");
    Logger lg;
    lg.sink = [](const std::string&) {
    };
    {
        Run R(lg);
        R.layout.T = 3;
        std::atomic<int> done{0};
        R.parallel([&](int) {
            for (int i = 0; i < 5; i++)
                R.sync();
            done++;
        });
        CHECK(done == 3 && !R.stop.load(), "an unstopped run with equal sync counts must just finish (%d done)",
              done.load());
    }
    {
        Run R(lg);
        R.layout.T = 3;
        std::atomic<int> passed{0};
        R.parallel([&](int tid) {
            if (tid == 0) {
                R.stop = true;
                return;
            }
            R.sync();
            R.sync();
            passed++;
        });
        CHECK(passed == 2 && R.stop.load(),
              "workers of a stopped run may make different numbers of sync() calls (%d passed)", passed.load());
    }
}

void run_run_parallel_tests() {
    test_exceptions();
    test_sync_protocol();
}
