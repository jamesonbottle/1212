// suite_summary.cpp - see suite_summary.h.
#include "engine/suite_summary.h"
#include <cstdio>
#include "build_version.h"
#include "engine/inject.h"

namespace ddr5 {

static void emit_skew(const char* prefix, const Stats& s, u64 regionBytes, const Logger& log) {
    u64 n = s.lines.load();
    if (n < 16)
        return;
    std::string out;
    for (int b = 6; b < 48 && (1ull << b) < regionBytes; b++) {
        double f = (double)s.abit[b].load() / (double)n;
        if (f >= 0.85 || f <= 0.15) {
            char buf[64];
            snprintf(buf, sizeof buf, " bit%d=%d(%.0f%%)", b, f >= 0.85 ? 1 : 0, 100.0 * (f >= 0.85 ? f : 1 - f));
            out += buf;
        }
    }
    if (out.empty())
        log.emitf("%saddress bits: errors are spread evenly (no single address bit explains them)\n", prefix);
    else
        log.emitf(
            "%saddress-bit skew (>=85%% of errors share a value):%s\n%s-> errors cluster on one side of these bits: "
            "suspect one rank/bank/row/subchannel region\n",
            prefix, out.c_str(), prefix);
}

std::string run_header(u64 regionBytes, int threads, u64 runSeed, bool memLocked) {
    std::string hdr;
    appendf(hdr, "---- ddr5test run, %.2f GiB, %d threads, seed 0x%016llX, version %s%s ----\n", gib(regionBytes),
            threads, (unsigned long long)runSeed, DDR5_VERSION, memLocked ? "" : ", memory NOT locked");
    return hdr;
}

void print_failure_detail(const Run& R, u64 bad, u64 regionBytes) {
    R.log.emitf("    %llu bad lines, %llu bits; first error %.1f s into this test (%.1f s into the run)\n",
                (unsigned long long)bad, (unsigned long long)R.test_stats().bits.load(),
                R.errors_view().firstErrTest.load(), R.errors_view().firstErrRun.load());
    emit_skew("    ", R.test_stats(), regionBytes, R.log);
    std::string l1 = "    DQ lane errors  : ";
    for (int l = 0; l < 32; l++)
        if (R.test_stats().lane[l])
            l1 += "[" + std::to_string(l) + "]=" + std::to_string(R.test_stats().lane[l].load()) + " ";
    std::string l2 = "    BL16 beat errors: ";
    for (int b = 0; b < 16; b++)
        if (R.test_stats().beat[b])
            l2 += "[" + std::to_string(b) + "]=" + std::to_string(R.test_stats().beat[b].load()) + " ";
    R.log.emit(l1 + "\n" + l2 + "\n");
    R.log.emitf("    x8 on-die-ECC codeword (8 lanes x 16 beats, assumed layout) bit-count 1/2/3-4/5+: "
                "%llu/%llu/%llu/%llu   re-read: transient=%llu stable=%llu unstable=%llu\n",
                (unsigned long long)R.test_stats().blk[0].load(), (unsigned long long)R.test_stats().blk[1].load(),
                (unsigned long long)R.test_stats().blk[2].load(), (unsigned long long)R.test_stats().blk[3].load(),
                (unsigned long long)R.test_stats().trans.load(), (unsigned long long)R.test_stats().stable.load(),
                (unsigned long long)R.test_stats().unstable.load());
}

void print_final_summary(const Run& R, const Cfg& cfg, const SuiteOutcome& o,
                         const std::vector<std::string>& failedNames) {
    const bool errors = R.run_stats().lines.load() != 0;
    // "no errors" next to a run that was cut short would read as a pass: say it did not finish
    const char* verdict = errors ? "ERRORS FOUND" : o.incomplete ? "INCOMPLETE, no errors found so far" : "no errors";
    std::string why = R.progress_view().stopReason;
    if (why.empty() && o.incomplete)
        why = errors && cfg.stopOnErr ? "stopped at the first error (--stop-on-error)"
                                      : "stopped before all tests finished (Ctrl-C or Stop)";
    R.log.emitf("\n%s %.0fs: %s (%llu bad lines, %d failing test runs)%s%s\n",
                o.incomplete ? "stopped after" : "finished in", o.elapsed, verdict,
                (unsigned long long)R.run_stats().lines.load(), o.failedTests, why.empty() ? "" : "  - ", why.c_str());
    // The start of the run said so once; a reader of the summary alone must not take "no errors" for a RAM test.
    if (!o.memLocked)
        R.log.emitf("WARNING: the memory was NOT locked into RAM, so the OS may have paged parts of it out: a clean "
                    "result proves little about the RAM\n");
    R.log.emitf("total coverage: %s%% of the %llu pages (4 KiB, virtual addresses) of the %.2f GiB tested region "
                "verified\n",
                percent_text(R.cover.pages_covered(), R.cover.pages_total()).c_str(),
                (unsigned long long)R.cover.pages_total(), gib(o.regionBytes));
    DDR5_INJECT(audit_report, R); // E2f: fault-injection builds only
    R.log.emitf("total verified passes: %.1fx\n", (double)R.progress_view().vtotal.load() / (double)o.regionBytes);
    if (R.errors_view().logFailed)
        R.log.emitf("WARNING: writing to the log file '%s' failed (see above): its error details are incomplete\n",
                    cfg.logFile.c_str());
    if (!failedNames.empty()) {
        R.log.emitf("tests with errors:\n");
        for (auto& n : failedNames)
            R.log.emitf("    %s\n", n.c_str());
    }
    if (R.run_stats().lines) {
        R.log.emitf("first error: %.1f s into the run   (run seed 0x%016llX)\nwhole run:\n",
                    R.errors_view().firstErrRun.load(), (unsigned long long)o.runSeed);
        emit_skew("    ", R.run_stats(), o.regionBytes, R.log);
    }
}

} // namespace ddr5
