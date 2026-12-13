// fpu_tests.cpp - unit tests for the FPU stress kernel.
#include "test_harness.h"
#include <cmath>
#include <cstring>
#include "engine/fpu.h"

// FPU stress kernel (D6).
TEST_CASE("fpu.fpu_kernel") {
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
    CHECK_MESSAGE(finite, "an FPU register left the finite range");
    CHECK_MESSAGE(changing, "an FPU register stopped changing");
    CHECK_MESSAGE(maxv < 100.0f, "FPU values must stay small (max " << (double)maxv << ")");
    CHECK_MESSAGE(periodic, "the kernel must be back at its start state after kFpuReseedLoops outer loops");
    CHECK_MESSAGE((std::isfinite(K.sink()) && K.sink() > 0.0f), "FpuKernel::sink() must be a finite positive number");
    FpuKernel A, B;
    A.run(7);
    B.run(3);
    B.run(4);
    CHECK_MESSAGE((memcmp(A.v, B.v, sizeof A.v) == 0 && A.loops == B.loops),
                  "run() must carry its state between calls");
}
