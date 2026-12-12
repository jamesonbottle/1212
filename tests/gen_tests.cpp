// gen_tests.cpp - unit tests for the gen module.
#include "test_harness.h"
#include <cmath>
#include <cstring>
#include "engine/gen.h"

// The 'sat' pattern table: every selectable (pattern, width) pair yields a non-empty
static void test_generators() {
    for (auto& sp : sat_table()) {
        CHECK(sp.len >= 1 && sp.len <= 64 && !(sp.len & (sp.len - 1)), "pattern %s len=%d (must be a power of two)",
              sp.name, sp.len);
        // the mask in sat_word must give exactly what the plain modulo of the pattern's definition gives
        u64 bad = 0;
        for (int rep = 0; rep < 4; rep++)
            for (u64 idx = 0; idx < 4096; idx++)
                bad += sat_word(sp, idx, rep) != sp.w[(idx >> rep) % (u64)sp.len];
        CHECK(!bad, "pattern %s: sat_word differs from the modulo form in %llu cases", sp.name,
              (unsigned long long)bad);
    }
    Gen g;
    g.kind = 1;
    g.seed = 99;
    Line a{}, b{}, c{};
    g.make(7, nullptr, false, a);
    g.make(7, nullptr, false, b);
    g.make(7, nullptr, true, c);
    bool same = !memcmp(&a, &b, kLineBytes), comp = true;
    for (int j = 0; j < 8; j++)
        comp &= (c.w[j] == ~a.w[j]);
    CHECK(same, "hash data must be a pure function of the line index");
    CHECK(comp, "inverted data must be the exact complement");
    Gen h;
    h.kind = 1;
    h.seed = 99;
    Line d{};
    h.make(8, nullptr, false, d);
    CHECK(memcmp(&a, &d, 64) != 0, "neighbouring lines must get different hash data");
}

// Every selectable hash mixer must avalanche
static void test_mixers() {
    const char* names[] = {"splitmix64", "murmur3 fmix64", "xorshift64*"};
    const Rng rngs[] = {Rng::SplitMix, Rng::Murmur, Rng::XorShift};
    const int N = 8192;
    static u32 cnt[64][64];
    for (int mode = 0; mode < 3; mode++) {
        memset(cnt, 0, sizeof cnt);
        u64 rs = 0x1234;
        for (int n = 0; n < N; n++) {
            rs = splitmix(rs);
            u64 h0 = mix64(rs, rngs[mode]);
            for (int i = 0; i < 64; i++) {
                u64 d = h0 ^ mix64(rs ^ (1ull << i), rngs[mode]);
                for (int j = 0; j < 64; j++)
                    cnt[i][j] += (d >> j) & 1;
            }
        }
        int bad = 0, dead = 0;
        double worst = 0;
        for (int i = 0; i < 64; i++)
            for (int j = 0; j < 64; j++) {
                double dev = std::fabs((double)cnt[i][j] / N - 0.5);
                worst = std::max(worst, dev);
                bad += dev > 0.06;
                dead += cnt[i][j] == 0;
            }
        CHECK(!bad && !dead,
              "%s: %d of 4096 input->output bit pairs biased by more than 0.06 (worst %.3f), %d never flip",
              names[mode], bad, worst, dead);
    }
}

void run_gen_tests() {
    test_generators();
    test_mixers();
}
