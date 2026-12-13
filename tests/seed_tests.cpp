// seed_tests.cpp - unit tests for the seed module.
#include "test_harness.h"
#include <set>
#include "engine/gen.h"
#include "engine/suite.h"
#include "engine/seed.h"

// One run seed must determine every random choice (hash seeds, random permutations)
TEST_CASE("seed.seed") {
    CHECK_MESSAGE(salt_for(5, 1) == salt_for(5, 1), "salt must be a pure function of (seed, loop)");
    CHECK_MESSAGE(
        (salt_for(5, 1) != salt_for(5, 2) && salt_for(5, 1) != salt_for(6, 1) && salt_for(0, 1) != salt_for(0, 2)),
        "salt must change with the seed and with the loop");
    CHECK_MESSAGE(fresh_seed() != fresh_seed(), "two runs without --seed must not get the same seed");
    Params p;
    p.m["data"] = "hash";
    p.m["seeds"] = "3";
    struct Sig {
        std::vector<u64> hash, perm;
    };
    auto sig = [&](u64 seed, u64 loop) {
        u64 salt = salt_for(seed, loop);
        Sig s;
        for (auto& v : build_vars(p, salt, Rng::Default, test_log))
            s.hash.push_back(v.g.seed);
        Order o;
        o.init(Order::RANDOM, 5000, 1, 1, salt);
        for (u64 i = 0; i < 64; i++)
            s.perm.push_back(o.at(i));
        return s;
    };
    Sig a = sig(42, 1), b = sig(42, 1), c = sig(43, 1), d = sig(42, 2);
    CHECK_MESSAGE((a.hash == b.hash && a.perm == b.perm),
                  "same seed and loop must reproduce the hash seeds and the random permutation");
    CHECK_MESSAGE((a.hash != c.hash && a.perm != c.perm),
                  "a different seed must change the hash seeds and the random permutation");
    CHECK_MESSAGE((a.hash != d.hash && a.perm != d.perm),
                  "a different loop must change the hash seeds and the random permutation");
    CHECK_MESSAGE(std::set<u64>(a.hash.begin(), a.hash.end()).size() == a.hash.size(),
                  "the seeds of one run must differ from each other");
}
