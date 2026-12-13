// run_tests.cpp - unit tests for the run module (window rotation, error report).
#include "test_harness.h"
#include <sstream>
#include "engine/run.h"
#include "engine/run_parallel.h"

// Window rotation: the windows of one chunk together cover every line (no never-tested tail)
TEST_CASE("run.windows") {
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
                CHECK_MESSAGE((v.n == wl && s + wl <= lines && v.g == s),
                              "view lines=" << (unsigned long long)lines << " wl=" << (unsigned long long)wl << " ctr="
                                            << (unsigned long long)ctr << " start=" << (unsigned long long)s);
                for (u64 i = s; i < s + wl && i < lines; i++)
                    cov[i] = 1;
            }
            u64 missed = 0;
            for (u64 i = 0; i < lines; i++)
                missed += !cov[i];
            CHECK_MESSAGE(missed == 0, "lines=" << (unsigned long long)lines << " wl=" << (unsigned long long)wl << ": "
                                                << (unsigned long long)missed << " lines never covered by any window");
            if (lines / wl >= 2)
                for (u64 ctr = 0; ctr < nw * 2; ctr++) {
                    View v = R.view(0, wl, ctr), d = R.dview(0, wl, ctr);
                    u64 sv = (u64)(v.base - fake) / 64, sd = (u64)(d.base - fake) / 64;
                    bool inb = sd + wl <= lines, disjoint = sd + wl <= sv || sv + wl <= sd;
                    CHECK_MESSAGE((inb && disjoint && d.g == sd),
                                  "dview lines=" << (unsigned long long)lines << " wl=" << (unsigned long long)wl
                                                 << " ctr=" << (unsigned long long)ctr << " victim="
                                                 << (unsigned long long)sv << " disturb=" << (unsigned long long)sd);
                }
        }
    }
}

// Run::report and the Logger formatting helpers.
TEST_CASE("run.report") {
    // appendf / emitf: output longer than any fixed buffer arrives whole
    {
        std::string s = "head:";
        appendf(s, "%s|%d", std::string(5000, 'q').c_str(), 42);
        CHECK_MESSAGE(s == "head:" + std::string(5000, 'q') + "|42",
                      "appendf lost or cut text (" << s.size() << " bytes)");
        std::string small;
        appendf(small, "%d-%s", 7, "ab");
        CHECK_MESSAGE(small == "7-ab", "appendf short output wrong: '" << small.c_str() << "'");
        std::string got;
        Logger lg;
        lg.sink = [&](const std::string& t) {
            got = t;
        };
        lg.emitf("[%s]", std::string(3000, 'z').c_str());
        CHECK_MESSAGE(got == "[" + std::string(3000, 'z') + "]",
                      "emitf cut a long message (" << got.size() << " bytes)");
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
        CHECK_MESSAGE(blocks.size() == 1, "one error must give one block, got " << blocks.size());
        if (blocks.size() == 1) {
            const std::string& b = blocks[0];
            std::vector<std::string> lines;
            std::stringstream ss(b);
            for (std::string l; std::getline(ss, l);)
                lines.push_back(l);
            CHECK_MESSAGE((!b.empty() && b.back() == '\n'), "the block must end with a newline");
            CHECK_MESSAGE(lines.size() == 9, "header + 8 qword lines expected, got " << lines.size() << " lines");
            CHECK_MESSAGE((!lines.empty() && lines[0].rfind("ERROR t=", 0) == 0 &&
                           lines[0].find("test=\"" + name + "\" verify thr=2 ") != std::string::npos &&
                           lines[0].find("bits=512 ") != std::string::npos &&
                           lines[0].find("x8-codewords[1b/2b/3-4b/5+b]=0/0/0/4 (logical check") != std::string::npos),
                          "header cut or malformed: '" << (lines.empty() ? "" : lines[0].c_str()) << "'");
            for (int j = 0; j < 8 && (size_t)j + 1 < lines.size(); j++) {
                char want[128];
                snprintf(want, sizeof want, "      qword %d: exp=%016llX act=%016llX xor=%016llX", j,
                         (unsigned long long)e.w[j], (unsigned long long)a.w[j], (unsigned long long)~0ull);
                CHECK_MESSAGE(lines[(size_t)j + 1] == want,
                              "qword line " << j << " wrong: '" << lines[(size_t)j + 1].c_str() << "'");
            }
        }
        CHECK_MESSAGE(R.error_count() == 1, "error_count " << (unsigned long long)R.error_count());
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
        CHECK_MESSAGE(counted == 400, "every error must be counted, got " << (unsigned long long)counted);
        CHECK_MESSAGE(blocks.size() == maxLog + 1, "maxLog (" << (unsigned long long)maxLog
                                                              << ") blocks and one cap note must be written, got "
                                                              << blocks.size());
        for (size_t i = 0; i + 1 < blocks.size(); i++)
            if (!isError(blocks[i])) {
                CHECK_MESSAGE(false, "a block is malformed or interleaved: '" << blocks[i].c_str() << "'");
                break;
            }
        CHECK_MESSAGE((!blocks.empty() && isCapNote(blocks.back()) &&
                       blocks.back().find("200 errors logged") != std::string::npos &&
                       blocks.back().find("--max-log") != std::string::npos),
                      "the last block must be the cap note: '" << (blocks.empty() ? "" : blocks.back().c_str()) << "'");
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
        CHECK_MESSAGE((counted == 400 && errs == 7 && notes == 1), "cap 7: counted "
                                                                       << (unsigned long long)counted << ", " << errs
                                                                       << " error blocks, " << notes << " notes");
    }
    // 0 = unlimited: all 400 are written and there is no cap note
    {
        u64 counted = 0;
        const std::vector<std::string> blocks = storm(0, counted);
        size_t notes = 0;
        for (const std::string& b : blocks)
            notes += isCapNote(b) ? 1 : 0;
        CHECK_MESSAGE((counted == 400 && blocks.size() == 400 && notes == 0),
                      "unlimited: counted " << (unsigned long long)counted << ", " << blocks.size() << " blocks, "
                                            << notes << " notes (want 400, 400, 0)");
    }
    // a cap larger than the number of errors never prints the note
    {
        u64 counted = 0;
        const std::vector<std::string> blocks = storm(401, counted);
        size_t notes = 0;
        for (const std::string& b : blocks)
            notes += isCapNote(b) ? 1 : 0;
        CHECK_MESSAGE((blocks.size() == 400 && notes == 0),
                      "cap above the error count: " << blocks.size() << " blocks, " << notes << " notes");
    }
}
