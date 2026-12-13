// run_status_tests.cpp - unit tests for run status and the status line.
#include "test_harness.h"
#include <atomic>
#include <chrono>
#include <mutex>
#include <thread>
#include "engine/run_status.h"
#include "engine/suite.h"

// Run lifecycle seen from the front-end side
TEST_CASE("run_status.run_status") {
    Settings st;
    st.megabytes = 8;
    st.threads = 2;
    st.largePages = false;
    st.allowUnlocked = true; // these runs test the engine, not the machine's memlock limit
    st.filter = "Bulk copy";
    st.loops = 1; // 0 would mean "until stopped"
    st.testSeconds = 1;
    st.seedSet = true;
    st.seed = 1;
    std::mutex mu;
    std::string text;
    Logger lg;
    lg.sink = [&](const std::string& t) {
        std::lock_guard<std::mutex> l(mu);
        text += t;
    };
    {
        Run R(lg);
        std::atomic<bool> done{false};
        int rc = -1;
        std::thread worker([&] {
            rc = run_suite(st, R);
            done = true;
        });
        bool sawRegion = false, sawStart = false;
        u64 lastV = 0;
        while (!done) {
            Run::Status s = R.status();
            sawRegion = sawRegion || s.regionBytes > 0;
            sawStart = sawStart || s.tStart > 0;
            CHECK_MESSAGE(s.vtotal >= lastV, "coverage counter went backwards");
            lastV = s.vtotal;
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
        }
        worker.join();
        Run::Status f = R.status();
        CHECK_MESSAGE(rc == 0, "run_suite on a clean run must return 0, got " << rc);
        CHECK_MESSAGE((text.find("finished in") != std::string::npos && text.find("no errors") != std::string::npos &&
                       text.find("INCOMPLETE") == std::string::npos),
                      "a clean run's summary must say finished / no errors, not INCOMPLETE");
        CHECK_MESSAGE((f.regionBytes == (8ull << 20) && f.tStart > 0 && f.errors == 0),
                      "final status wrong: region " << (unsigned long long)f.regionBytes << " start " << f.tStart
                                                    << " errors " << (unsigned long long)f.errors);
        CHECK_MESSAGE((sawRegion || sawStart || f.regionBytes), "status never showed the run");
    }
    {
        text.clear();
        Run R(lg);
        R.stop = true; // Stop pressed while the run is still starting up
        int rc = run_suite(st, R);
        // docs/fix-list.md #3: a run stopped before it finished must not look like a pass
        CHECK_MESSAGE(rc == kExitIncomplete,
                      "run_suite with stop already set must return " << kExitIncomplete << " (incomplete), got " << rc);
        CHECK_MESSAGE(text.find("[loop") == std::string::npos,
                      "a Stop requested before the start was lost: a test ran");
        CHECK_MESSAGE((text.find("stopped after") != std::string::npos &&
                       text.find("INCOMPLETE") != std::string::npos && text.find("finished in") == std::string::npos),
                      "the summary of a stopped run must say stopped / INCOMPLETE, not finished");
    }
    { // a stop the user asked for in advance (--minutes) is a finished run: exit 0, the reason in the summary
        text.clear();
        Settings tl = st;
        tl.loops = 0; // until stopped: only the time limit ends it
        tl.minutes = 0.01;
        Run R(lg);
        int rc = run_suite(tl, R);
        CHECK_MESSAGE(rc == 0, "a run ended by its own --minutes limit must return 0, got " << rc);
        CHECK_MESSAGE(
            (text.find("time limit reached") != std::string::npos && text.find("INCOMPLETE") == std::string::npos),
            "a run ended by its time limit must name the reason and not say INCOMPLETE");
    }
}

TEST_CASE("run_status.status_line") {
    const std::string got = status_line(12.4, "Solid", 3.46, "12.5", 7, 3);
    const std::string want =
        "  [   12s] Solid" + std::string(45, ' ') + "   3.5 GB/s  cov  12.5%  errors: 7 (this test 3)";
    CHECK_MESSAGE(got == want, "status line wrong: '" << got.c_str() << "'");
    // a long test name is cut to 50 characters, the largest numbers still fit
    const std::string longName(80, 'x');
    const std::string big = status_line(99999.0, longName, 99.9, "100.0", ~0ull, ~0ull);
    CHECK_MESSAGE((big.find(std::string(50, 'x') + " ") != std::string::npos &&
                   big.find(std::string(51, 'x')) == std::string::npos && big.size() < 220 &&
                   big.find("errors: 18446744073709551615 (this test 18446744073709551615)") != std::string::npos),
                  "long name / large numbers: '" << big.c_str() << "'");
    CHECK_MESSAGE(status_line(0, "", 0, "0.0", 0, 0).find("cov   0.0%  errors: 0 (this test 0)") != std::string::npos,
                  "empty status line wrong");
}
