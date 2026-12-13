#pragma once
// fpu.h - the FPU stress (--fpu): a float kernel that runs on extra threads next to the memory tests.
#include <atomic>
#include <functional>
#include <thread>
#include <vector>
#include "engine/types.h"

namespace ddr5 {

// The arithmetic of one FPU stress thread (--fpu), exposed so the unit tests can run it.
constexpr int kFpuInner = 20000;
constexpr u64 kFpuReseedLoops = 1000;
struct FpuKernel {
    float v[8][8];
    u64 loops = 0; // outer loops since the last re-seed
    FpuKernel() { reseed(); }
    void reseed();
    void run(unsigned outer);
    float sink() const;
};

// One stress thread: runs FpuKernel at a lowered priority until `stop` is set.
void fpu_stress(std::atomic<bool>& stop);

// The FPU stress threads (--stress-fpu): they run next to the memory tests for the length of the run.
struct FpuThreads {
    std::atomic<bool> halt{false};
    std::vector<std::thread> th;
    void start(int n) {
        for (int i = 0; i < n; i++)
            th.emplace_back(fpu_stress, std::ref(halt));
    }
    void stop() {
        halt = true;
        for (auto& t : th)
            if (t.joinable())
                t.join();
    }
};

} // namespace ddr5
