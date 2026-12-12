// flush_tests.cpp - unit tests for the flush module.
#include "test_harness.h"
#include <cstring>
#include "engine/lineio.h"
#include "engine/flush.h"

static void test_flush_mode() {
    const bool has = cpu_has_clflushopt();
    set_flush_mode(FlushMode::ClFlush);
    CHECK(!flush_uses_opt() && !strcmp(flush_mode_name(), "CLFLUSH"), "ClFlush must force plain CLFLUSH");
    set_flush_mode(FlushMode::Auto);
    CHECK(flush_uses_opt() == has, "Auto must use CLFLUSHOPT iff the CPU has it (cpu=%d)", (int)has);
    set_flush_mode(FlushMode::ClFlushOpt);
    CHECK(flush_uses_opt() == has, "ClFlushOpt must fall back to CLFLUSH on a CPU without it (cpu=%d)", (int)has);
    CHECK(!strcmp(flush_mode_name(), has ? "CLFLUSHOPT" : "CLFLUSH"), "mode name does not match the instruction used");
    for (FlushMode m : {FlushMode::ClFlush, FlushMode::Auto}) {
        set_flush_mode(m);
        using io = IO<32, 0, 1>;
        alignas(64) Line mem[4];
        for (u64 i = 0; i < 4; i++) {
            Line e;
            for (u64 k = 0; k < 8; k++)
                e.w[k] = splitmix(i * 8 + k);
            io::store(&mem[i], e);
            Line act;
            CHECK(io::verify(&mem[i], e, act), "mode %d: flushed store/verify of line %d failed", (int)m, (int)i);
            e.w[3] ^= 1;
            CHECK(!io::verify(&mem[i], e, act) && act.w[3] == (e.w[3] ^ 1),
                  "mode %d: a wrong expectation must be reported with the data actually read", (int)m);
        }
    }
    set_flush_mode(FlushMode::Auto);
}

void run_flush_tests() {
    test_flush_mode();
}
