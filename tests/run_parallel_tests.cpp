// run_parallel_tests.cpp - unit tests for Run::parallel (exceptions in workers and in run_suite, barrier protocol).
#include "test_harness.h"
#include <atomic>
#include <chrono>
#include <stdexcept>
#include <thread>
#include "engine/run_parallel.h"
#include "engine/suite.h"

// Exceptions: nothing that goes wrong in a worker or in run_suite's own code may end
TEST_CASE("run_parallel.exceptions") {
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
        CHECK_MESSAGE((caught && what == "boom 1"),
                      "parallel() must rethrow the worker's exception, got '" << what.c_str() << "'");
        CHECK_MESSAGE(finished == 2, "the other workers must finish, " << finished.load() << " did");
        CHECK_MESSAGE(R.stop.load(), "a failed worker must stop the run");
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
        CHECK_MESSAGE((caught && passed == 1), "a thrower must release a worker waiting at the barrier (caught "
                                                   << (int)caught << ", passed " << passed.load() << ")");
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
        CHECK_MESSAGE(thrown, "the test hook never fired");
        CHECK_MESSAGE(rc == 3, "an exception inside run_suite must give exit code 3, got " << rc);
        CHECK_MESSAGE(text.find("internal error: boom 3") != std::string::npos, "the exception must be logged");
        CHECK_MESSAGE(R.layout.region == nullptr, "the region must be released on the exception path");
    }
}

// Barrier protocol (G1, see run.h): the helper that compares the workers' sync() counts
TEST_CASE("run_parallel.sync_protocol") {
    CHECK_MESSAGE(
        (sync_count_mismatch({}) == -1 && sync_count_mismatch({7}) == -1 && sync_count_mismatch({3, 3, 3}) == -1),
        "equal counts (or no workers) are no mismatch");
    CHECK_MESSAGE((sync_count_mismatch({3, 3, 4}) == 2 && sync_count_mismatch({3, 2, 3}) == 1 &&
                   sync_count_mismatch({0, 1}) == 1),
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
        CHECK_MESSAGE((done == 3 && !R.stop.load()),
                      "an unstopped run with equal sync counts must just finish (" << done.load() << " done)");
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
        CHECK_MESSAGE((passed == 2 && R.stop.load()),
                      "workers of a stopped run may make different numbers of sync() calls (" << passed.load()
                                                                                              << " passed)");
    }
}
