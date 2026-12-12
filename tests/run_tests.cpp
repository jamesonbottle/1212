// run_tests.cpp - unit tests for the run module.
#include "test_harness.h"
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstring>
#include <mutex>
#include <sstream>
#include <stdexcept>
#include <thread>
#include "engine/suite.h"
#include "engine/run.h"
#include "engine/run_status.h"

// Window rotation: the windows of one chunk together cover every line (no never-tested tail)
static void test_windows() {
    u8* fake = (u8*)0x100000;
    for (u64 lines :
         {4096ull * 2, 4096ull * 3, 4096ull * 5 + 123, 32768ull * 7 + 4096, 1000000ull, 8388608ull + 4096 * 3 + 1}) {
        for (u64 wl : {4096ull, 8192ull, 65536ull, 524288ull, 3000000ull}) {
            if (wl >= lines)
                continue;
            Run R(test_log);
            R.layout.T = 1;
            R.layout.chunks.push_back({fake, lines, 0});
            u64 nw = (lines + wl - 1) / wl;
            std::vector<u8> cov(lines, 0);
            for (u64 ctr = 0; ctr < nw; ctr++) {
                View v = R.view(0, wl, ctr);
                u64 s = (u64)(v.base - fake) / 64;
                CHECK(v.n == wl && s + wl <= lines && v.g == s, "view lines=%llu wl=%llu ctr=%llu start=%llu",
                      (unsigned long long)lines, (unsigned long long)wl, (unsigned long long)ctr,
                      (unsigned long long)s);
                for (u64 i = s; i < s + wl && i < lines; i++)
                    cov[i] = 1;
            }
            u64 missed = 0;
            for (u64 i = 0; i < lines; i++)
                missed += !cov[i];
            CHECK(missed == 0, "lines=%llu wl=%llu: %llu lines never covered by any window", (unsigned long long)lines,
                  (unsigned long long)wl, (unsigned long long)missed);
            if (lines / wl >= 2)
                for (u64 ctr = 0; ctr < nw * 2; ctr++) {
                    View v = R.view(0, wl, ctr), d = R.dview(0, wl, ctr);
                    u64 sv = (u64)(v.base - fake) / 64, sd = (u64)(d.base - fake) / 64;
                    bool inb = sd + wl <= lines, disjoint = sd + wl <= sv || sv + wl <= sd;
                    CHECK(inb && disjoint && d.g == sd, "dview lines=%llu wl=%llu ctr=%llu victim=%llu disturb=%llu",
                          (unsigned long long)lines, (unsigned long long)wl, (unsigned long long)ctr,
                          (unsigned long long)sv, (unsigned long long)sd);
                }
        }
    }
}

// Run lifecycle seen from the front-end side
static void test_run_status() {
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
            CHECK(s.vtotal >= lastV, "coverage counter went backwards");
            lastV = s.vtotal;
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
        }
        worker.join();
        Run::Status f = R.status();
        CHECK(rc == 0, "run_suite on a clean run must return 0, got %d", rc);
        CHECK(text.find("finished in") != std::string::npos && text.find("no errors") != std::string::npos &&
                  text.find("INCOMPLETE") == std::string::npos,
              "a clean run's summary must say finished / no errors, not INCOMPLETE");
        CHECK(f.regionBytes == (8ull << 20) && f.tStart > 0 && f.errors == 0,
              "final status wrong: region %llu start %.2f errors %llu", (unsigned long long)f.regionBytes, f.tStart,
              (unsigned long long)f.errors);
        CHECK(sawRegion || sawStart || f.regionBytes, "status never showed the run");
    }
    {
        text.clear();
        Run R(lg);
        R.stop = true; // Stop pressed while the run is still starting up
        int rc = run_suite(st, R);
        // docs/history/FIXES.md #3: a run stopped before it finished must not look like a pass
        CHECK(rc == kExitIncomplete, "run_suite with stop already set must return %d (incomplete), got %d",
              kExitIncomplete, rc);
        CHECK(text.find("[loop") == std::string::npos, "a Stop requested before the start was lost: a test ran");
        CHECK(text.find("stopped after") != std::string::npos && text.find("INCOMPLETE") != std::string::npos &&
                  text.find("finished in") == std::string::npos,
              "the summary of a stopped run must say stopped / INCOMPLETE, not finished");
    }
    { // a stop the user asked for in advance (--minutes) is a finished run: exit 0, the reason in the summary
        text.clear();
        Settings tl = st;
        tl.loops = 0; // until stopped: only the time limit ends it
        tl.minutes = 0.01;
        Run R(lg);
        int rc = run_suite(tl, R);
        CHECK(rc == 0, "a run ended by its own --minutes limit must return 0, got %d", rc);
        CHECK(text.find("time limit reached") != std::string::npos && text.find("INCOMPLETE") == std::string::npos,
              "a run ended by its time limit must name the reason and not say INCOMPLETE");
    }
}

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

// The loops the algos share (G2): claim_windows, for_jobs, walk_n, walk, walk_pages.
static void test_job_helpers() {
    Logger lg;
    lg.sink = [](const std::string&) {
    };
    { // claim_windows: consecutive per test, independent between tests
        Run R(lg);
        R.testName = "a";
        CHECK(R.claim_windows(3) == 0 && R.claim_windows(2) == 3 && R.claim_windows(0) == 5,
              "claims of one test must follow each other");
        R.testName = "b";
        CHECK(R.claim_windows(4) == 0, "another test starts at 0 again");
        R.testName = "a";
        CHECK(R.claim_windows(1) == 5, "going back to the first test continues after its claims");
    }
    { // for_jobs: every thread runs every job once, in order, and nobody starts job k + 1 before all finished job k
        Run R(lg);
        R.layout.T = 3;
        std::vector<std::vector<size_t>> seen(3);
        std::atomic<int> finished[4];
        for (auto& f : finished)
            f = 0;
        std::atomic<int> early{0};
        R.parallel([&](int tid) {
            for_jobs(R, 4, [&](size_t ji) {
                seen[(size_t)tid].push_back(ji);
                if (ji > 0 && finished[ji - 1].load() != 3)
                    early++; // the sync() after the previous job was missing
                if (tid == 0)
                    std::this_thread::sleep_for(std::chrono::milliseconds(20)); // the slow thread
                finished[ji]++;
            });
        });
        const std::vector<size_t> all = {0, 1, 2, 3};
        CHECK(seen[0] == all && seen[1] == all && seen[2] == all, "every thread must run jobs 0..3 once, in order");
        CHECK(early == 0, "%d thread(s) started a job before all threads finished the previous one", early.load());
    }
    { // for_jobs: a Stop that is already set runs no job at all
        Run R(lg);
        R.layout.T = 2;
        R.stop = true;
        std::atomic<int> ran{0};
        R.parallel([&](int) { for_jobs(R, 5, [&](size_t) { ran++; }); });
        CHECK(ran == 0, "a stopped run must not start a job (%d ran)", ran.load());
    }
    { // for_jobs: a Stop raised inside job 1 (before its sync) ends the loop after job 1 on every thread. A slow
      // thread may see the Stop before it starts job 1 and skip it, so only thread 0 is sure to have run job 1.
        Run R(lg);
        R.layout.T = 3;
        std::vector<std::vector<size_t>> seen(3);
        R.parallel([&](int tid) {
            for_jobs(R, 6, [&](size_t ji) {
                seen[(size_t)tid].push_back(ji);
                if (ji == 1 && tid == 0)
                    R.stop = true;
            });
        });
        bool prefix = true;
        for (const auto& s : seen)
            for (size_t k = 0; k < s.size(); k++)
                prefix = prefix && s[k] == k && k < 2; // in order, nothing after job 1
        CHECK(prefix, "no thread may run a job after the Stop-raising job 1");
        CHECK(seen[0] == std::vector<size_t>({0, 1}), "the thread that raised the Stop ran jobs 0 and 1");
        CHECK(seen[1].size() >= 1 && seen[2].size() >= 1, "every thread ran job 0 (the Stop came later)");
    }
    { // walk_n: the sweep, and when it polls Stop
        Run R(lg);
        std::vector<u64> v;
        walk_n(R, 5, [&](u64 q) { v.push_back(q); });
        CHECK(v == std::vector<u64>({0, 1, 2, 3, 4}), "walk_n visits 0..n-1 in order");
        u64 c = 0;
        walk_n(R, 0, [&](u64) { c++; });
        CHECK(c == 0, "walk_n with n = 0 visits nothing");
        c = 0;
        walk_n(R, 3 * kTickLines, [&](u64) { c++; });
        CHECK(c == 3 * kTickLines, "walk_n without a Stop visits everything (%llu)", (unsigned long long)c);
        c = 0;
        walk_n(R, 3 * kTickLines, [&](u64 q) {
            c++;
            if (q == 10)
                R.stop = true;
        });
        CHECK(c == kTickLines, "walk_n ends at the first poll after the Stop, %llu steps (poll every %llu)",
              (unsigned long long)c, (unsigned long long)kTickLines);
        c = 0; // R.stop is still set: fewer steps than one poll interval never look at it
        walk_n(R, 100, [&](u64) { c++; });
        CHECK(c == 100, "under one poll interval nothing polls Stop (%llu)", (unsigned long long)c);
        c = 0;
        walk_n(R, 2 * kTickLines, [&](u64) { c++; });
        CHECK(c == kTickLines, "a Stop that is set before the walk ends it at the first poll (%llu)",
              (unsigned long long)c);
    }
    { // walk goes through an order: the same positions, the same polling
        Run R(lg);
        Order o;
        o.init(Order::SEQ, 6, 1, 0, 0);
        std::vector<u64> up, down;
        walk(R, o, false, [&](u64 i) { up.push_back(i); });
        walk(R, o, true, [&](u64 i) { down.push_back(i); });
        CHECK(up == std::vector<u64>({0, 1, 2, 3, 4, 5}) && down == std::vector<u64>({5, 4, 3, 2, 1, 0}),
              "walk over a seq order, up and down");
        Order r;
        r.init(Order::RANDOM, 1000, 1, 3, 0);
        std::vector<int> hit(1000, 0);
        walk(R, r, false, [&](u64 i) { hit[(size_t)i]++; });
        bool once = true;
        for (int h : hit)
            once = once && h == 1;
        CHECK(once, "walk over a random order visits every line exactly once");
        Order big;
        big.init(Order::SEQ, 2 * kTickLines, 1, 0, 0);
        u64 c = 0;
        walk(R, big, false, [&](u64 i) {
            c++;
            if (i == 5)
                R.stop = true;
        });
        CHECK(c == kTickLines, "walk polls Stop at the same interval as walk_n (%llu steps)", (unsigned long long)c);
    }
    { // walk_pages: Stop is polled before every page
        Run R(lg);
        static_assert(kPagesPerTick * kLinesPerPage == kTickLines, "one page tick is one line tick");
        u64 c = 0;
        walk_pages(R, 3 * kPagesPerTick + 5, [&](u64) { c++; });
        CHECK(c == 3 * kPagesPerTick + 5, "walk_pages without a Stop visits everything (%llu)", (unsigned long long)c);
        c = 0;
        walk_pages(R, 0, [&](u64) { c++; });
        CHECK(c == 0, "walk_pages with n = 0 visits nothing");
        c = 0;
        walk_pages(R, 100000, [&](u64 q) {
            c++;
            if (q == 6)
                R.stop = true;
        });
        CHECK(c == 7, "a Stop in page 6 must end the loop right after it, %llu pages ran", (unsigned long long)c);
        c = 0;
        walk_pages(R, 100000, [&](u64) { c++; });
        CHECK(c == 0, "a Stop that is already set must not visit a single page (%llu)", (unsigned long long)c);
    }
}

// FPU stress kernel (D6).
static void test_fpu_kernel() {
    FpuKernel K;
    float start[8][8], prev[8][8];
    memcpy(start, K.v, sizeof start);
    bool finite = true, changing = true, periodic = true;
    float maxv = 0;
    for (u64 n = 1; n <= 2 * kFpuReseedLoops + kFpuReseedLoops / 2; n++) {
        memcpy(prev, K.v, sizeof prev);
        K.run(1);
        for (int i = 0; i < 8; i++) {
            if (K.v[i][0] == prev[i][0])
                changing = false; // register i did not change in a whole outer loop
            for (int l = 0; l < 8; l++) {
                if (!std::isfinite(K.v[i][l]))
                    finite = false;
                maxv = std::max(maxv, std::fabs(K.v[i][l]));
            }
        }
        if (n % kFpuReseedLoops == 0 && memcmp(K.v, start, sizeof start) != 0)
            periodic = false;
    }
    CHECK(finite, "an FPU register left the finite range");
    CHECK(changing, "an FPU register stopped changing");
    CHECK(maxv < 100.0f, "FPU values must stay small (max %g)", (double)maxv);
    CHECK(periodic, "the kernel must be back at its start state after kFpuReseedLoops outer loops");
    CHECK(std::isfinite(K.sink()) && K.sink() > 0.0f, "FpuKernel::sink() must be a finite positive number");
    FpuKernel A, B;
    A.run(7);
    B.run(3);
    B.run(4);
    CHECK(memcmp(A.v, B.v, sizeof A.v) == 0 && A.loops == B.loops, "run() must carry its state between calls");
}

// Run::report and the Logger formatting helpers.
static void test_report() {
    // appendf / emitf: output longer than any fixed buffer arrives whole
    {
        std::string s = "head:";
        appendf(s, "%s|%d", std::string(5000, 'q').c_str(), 42);
        CHECK(s == "head:" + std::string(5000, 'q') + "|42", "appendf lost or cut text (%zu bytes)", s.size());
        std::string small;
        appendf(small, "%d-%s", 7, "ab");
        CHECK(small == "7-ab", "appendf short output wrong: '%s'", small.c_str());
        std::string got;
        Logger lg;
        lg.sink = [&](const std::string& t) {
            got = t;
        };
        lg.emitf("[%s]", std::string(3000, 'z').c_str());
        CHECK(got == "[" + std::string(3000, 'z') + "]", "emitf cut a long message (%zu bytes)", got.size());
    }
    alignas(64) static u8 mem[64 * 8];
    Line e, a; // worst case: every qword differs, in every bit
    for (int j = 0; j < 8; j++) {
        e.w[j] = 0x0123456789ABCDEFull * (u64)(j + 1);
        a.w[j] = ~e.w[j];
    }
    // one error with a very long test name
    {
        std::vector<std::string> blocks;
        Logger lg;
        lg.sink = [&](const std::string& t) {
            blocks.push_back(t);
        };
        Run R(lg);
        R.layout.region = mem;
        const std::string name(3000, 'n');
        R.set_label(name);
        R.report(2, mem + 64, e, a, "verify", false);
        CHECK(blocks.size() == 1, "one error must give one block, got %zu", blocks.size());
        if (blocks.size() == 1) {
            const std::string& b = blocks[0];
            std::vector<std::string> lines;
            std::stringstream ss(b);
            for (std::string l; std::getline(ss, l);)
                lines.push_back(l);
            CHECK(!b.empty() && b.back() == '\n', "the block must end with a newline");
            CHECK(lines.size() == 9, "header + 8 qword lines expected, got %zu lines", lines.size());
            CHECK(!lines.empty() && lines[0].rfind("ERROR t=", 0) == 0 &&
                      lines[0].find("test=\"" + name + "\" verify thr=2 ") != std::string::npos &&
                      lines[0].find("bits=512 ") != std::string::npos &&
                      lines[0].find("x8-codewords[1b/2b/3-4b/5+b]=0/0/0/4 (logical check") != std::string::npos,
                  "header cut or malformed: '%.160s'", lines.empty() ? "" : lines[0].c_str());
            for (int j = 0; j < 8 && (size_t)j + 1 < lines.size(); j++) {
                char want[128];
                snprintf(want, sizeof want, "      qword %d: exp=%016llX act=%016llX xor=%016llX", j,
                         (unsigned long long)e.w[j], (unsigned long long)a.w[j], (unsigned long long)~0ull);
                CHECK(lines[(size_t)j + 1] == want, "qword line %d wrong: '%s'", j, lines[(size_t)j + 1].c_str());
            }
        }
        CHECK(R.error_count() == 1, "error_count %llu", (unsigned long long)R.error_count());
    }
    // 4 threads report 100 errors each; `cap` = Cfg::maxLog (0 = unlimited). Returns the blocks written.
    auto storm = [&](u64 cap, u64& counted) {
        std::vector<std::string> blocks;
        Logger lg;
        lg.sink = [&](const std::string& t) {
            blocks.push_back(t);
        };
        Run R(lg);
        R.set_max_log(cap);
        R.layout.region = mem;
        R.set_label("report storm");
        R.layout.T = 4;
        R.parallel([&](int tid) {
            for (int i = 0; i < 100; i++)
                R.report(tid, mem + 64 * (size_t)((tid + i) % 8), e, a, "verify", false);
        });
        counted = R.error_count();
        return blocks;
    };
    auto isError = [](const std::string& b) {
        return b.rfind("ERROR t=", 0) == 0 && std::count(b.begin(), b.end(), '\n') == 9;
    };
    auto isCapNote = [](const std::string& b) {
        return b.rfind("NOTE: error log limit reached", 0) == 0;
    };
    // default cap: exactly maxLog error blocks, then the cap note once, and every error still counted
    {
        const u64 maxLog = Cfg().maxLog;
        u64 counted = 0;
        const std::vector<std::string> blocks = storm(maxLog, counted);
        CHECK(counted == 400, "every error must be counted, got %llu", (unsigned long long)counted);
        CHECK(blocks.size() == maxLog + 1, "maxLog (%llu) blocks and one cap note must be written, got %zu",
              (unsigned long long)maxLog, blocks.size());
        for (size_t i = 0; i + 1 < blocks.size(); i++)
            if (!isError(blocks[i])) {
                CHECK(false, "a block is malformed or interleaved: '%.120s'", blocks[i].c_str());
                break;
            }
        CHECK(!blocks.empty() && isCapNote(blocks.back()) &&
                  blocks.back().find("200 errors logged") != std::string::npos &&
                  blocks.back().find("--max-log") != std::string::npos,
              "the last block must be the cap note: '%.160s'", blocks.empty() ? "" : blocks.back().c_str());
    }
    // a custom cap
    {
        u64 counted = 0;
        const std::vector<std::string> blocks = storm(7, counted);
        size_t errs = 0, notes = 0;
        for (const std::string& b : blocks) {
            errs += isError(b) ? 1 : 0;
            notes += isCapNote(b) ? 1 : 0;
        }
        CHECK(counted == 400 && errs == 7 && notes == 1, "cap 7: counted %llu, %zu error blocks, %zu notes",
              (unsigned long long)counted, errs, notes);
    }
    // 0 = unlimited: all 400 are written and there is no cap note
    {
        u64 counted = 0;
        const std::vector<std::string> blocks = storm(0, counted);
        size_t notes = 0;
        for (const std::string& b : blocks)
            notes += isCapNote(b) ? 1 : 0;
        CHECK(counted == 400 && blocks.size() == 400 && notes == 0,
              "unlimited: counted %llu, %zu blocks, %zu notes (want 400, 400, 0)", (unsigned long long)counted,
              blocks.size(), notes);
    }
    // a cap larger than the number of errors never prints the note
    {
        u64 counted = 0;
        const std::vector<std::string> blocks = storm(401, counted);
        size_t notes = 0;
        for (const std::string& b : blocks)
            notes += isCapNote(b) ? 1 : 0;
        CHECK(blocks.size() == 400 && notes == 0, "cap above the error count: %zu blocks, %zu notes", blocks.size(),
              notes);
    }
}

static void test_status_line() {
    const std::string got = status_line(12.4, "Solid", 3.46, "12.5", 7, 3);
    const std::string want =
        "  [   12s] Solid" + std::string(45, ' ') + "   3.5 GB/s  cov  12.5%  errors: 7 (this test 3)";
    CHECK(got == want, "status line wrong: '%s'", got.c_str());
    // a long test name is cut to 50 characters, the largest numbers still fit
    const std::string longName(80, 'x');
    const std::string big = status_line(99999.0, longName, 99.9, "100.0", ~0ull, ~0ull);
    CHECK(big.find(std::string(50, 'x') + " ") != std::string::npos &&
              big.find(std::string(51, 'x')) == std::string::npos && big.size() < 220 &&
              big.find("errors: 18446744073709551615 (this test 18446744073709551615)") != std::string::npos,
          "long name / large numbers: '%s'", big.c_str());
    CHECK(status_line(0, "", 0, "0.0", 0, 0).find("cov   0.0%  errors: 0 (this test 0)") != std::string::npos,
          "empty status line wrong");
}

void run_run_tests() {
    test_windows();
    test_run_status();
    test_exceptions();
    test_sync_protocol();
    test_job_helpers();
    test_fpu_kernel();
    test_report();
    test_status_line();
}
