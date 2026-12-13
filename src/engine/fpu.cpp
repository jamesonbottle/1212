// fpu.cpp - see fpu.h.
#include "engine/fpu.h"
#include "engine/platform.h"

namespace ddr5 {

// Keeps the FPU loop from being optimised away.
static std::atomic<float> g_fpu_sink{0};

void FpuKernel::reseed() {
    for (int i = 0; i < 8; i++)
        for (int l = 0; l < 8; l++)
            v[i][l] = 1.0f + 0.01f * (float)i;
    loops = 0;
}
void FpuKernel::run(unsigned outer) {
    __m256 x[8];
    for (int i = 0; i < 8; i++)
        x[i] = _mm256_loadu_ps(v[i]);
    const __m256 m = _mm256_set1_ps(1.0000001f), k = _mm256_set1_ps(0.0000001f);
    for (unsigned o = 0; o < outer; o++) {
        for (int it = 0; it < kFpuInner; it++)
            for (int i = 0; i < 8; i++)
                x[i] = _mm256_add_ps(_mm256_mul_ps(x[i], m), k);
        if (++loops >= kFpuReseedLoops) {
            loops = 0;
            for (int i = 0; i < 8; i++)
                x[i] = _mm256_set1_ps(1.0f + 0.01f * (float)i);
        }
    }
    for (int i = 0; i < 8; i++)
        _mm256_storeu_ps(v[i], x[i]);
}
float FpuKernel::sink() const {
    float s = 0;
    for (int i = 0; i < 8; i++)
        s += v[i][0];
    return s;
}

// Priority and pinning (decided 2026-11-13, D6)
void fpu_stress(std::atomic<bool>& stop) {
    plat::lower_priority();
    FpuKernel K;
    while (!stop.load(std::memory_order_relaxed)) {
        K.run(1);
        g_fpu_sink.store(g_fpu_sink.load(std::memory_order_relaxed) + K.sink(), std::memory_order_relaxed);
    }
}

} // namespace ddr5
