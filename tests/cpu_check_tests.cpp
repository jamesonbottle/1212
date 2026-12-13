// cpu_check_tests.cpp - unit tests for the cpu check module.
#include "test_harness.h"
#include <cstring>
#include "engine/cpu_check.h"

// --cache (Settings::cacheMode) must reach every algo that has a flush / nt key, evolve included
TEST_CASE("cpu_check.avx2_check") {
    const unsigned avxBits = (1u << 27) | (1u << 28); // OSXSAVE + AVX in CPUID.1:ECX
    const unsigned avx2Bit = 1u << 5;                 // CPUID.(7,0):EBX
    const unsigned long long ymm = 0x7;               // XCR0: x87 + SSE + YMM state
    using S = Avx2Status;
    CHECK_MESSAGE(avx2_decide(true, avxBits, avx2Bit, ymm) == S::Ok, "a CPU with AVX2 and YMM state enabled must pass");
    CHECK_MESSAGE(avx2_decide(true, avxBits, avx2Bit, 0x3) == S::NoOs, "YMM state off in XCR0 must be NoOs");
    CHECK_MESSAGE(avx2_decide(true, avxBits, avx2Bit, 0x5) == S::NoOs, "SSE state off in XCR0 must be NoOs");
    CHECK_MESSAGE(avx2_decide(true, avxBits, avx2Bit, 0xE7) == S::Ok,
                  "extra XCR0 bits (AVX-512 state) must not matter");
    CHECK_MESSAGE(avx2_decide(true, (1u << 28), avx2Bit, ymm) == S::NoOs,
                  "no OSXSAVE must be NoOs (XGETBV would fault)");
    CHECK_MESSAGE(avx2_decide(true, avxBits, 0, ymm) == S::NoCpu, "no AVX2 bit must be NoCpu");
    CHECK_MESSAGE(avx2_decide(true, (1u << 27), avx2Bit, ymm) == S::NoCpu,
                  "AVX2 bit without the AVX bit must be NoCpu");
    CHECK_MESSAGE(avx2_decide(false, avxBits, avx2Bit, ymm) == S::NoCpu,
                  "no CPUID leaf 7 must be NoCpu, whatever EBX holds");
    CHECK_MESSAGE(avx2_decide(true, 0, 0, 0) == S::NoCpu, "all zero (an old CPU) must be NoCpu");
    CHECK_MESSAGE(avx2_message(S::Ok) == nullptr, "Ok has no message");
    CHECK_MESSAGE((avx2_message(S::NoCpu) && avx2_message(S::NoOs) &&
                   strcmp(avx2_message(S::NoCpu), avx2_message(S::NoOs)) != 0 &&
                   strstr(avx2_message(S::NoCpu), "AVX2") && strstr(avx2_message(S::NoOs), "operating system")),
                  "the two failures need different texts that name the problem");
    // This test program is itself compiled for AVX2 and has been running AVX2 code since main()
    CHECK_MESSAGE(avx2_status() == S::Ok, "this machine runs AVX2 code, so avx2_status() must be Ok");
}
