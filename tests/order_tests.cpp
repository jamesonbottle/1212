// order_tests.cpp - unit tests for the order module.
#include "test_harness.h"
#include "engine/order.h"

// Every address order must visit each of the n lines exactly once, ascending and descending.
TEST_CASE("order.orders") {
    const u64 ns[] = {1, 2, 3, 4, 5, 7, 64, 100, 1000, 4096, 5000, 32768, 32768 + 17, 65536 + 4095};
    const struct {
        Order::K k;
        const char* name;
    } kinds[] = {{Order::SEQ, "seq"},       {Order::STRIDE, "stride"}, {Order::RANDOM, "random"},
                 {Order::BITREV, "bitrev"}, {Order::GRAY, "gray"},     {Order::BUTTERFLY, "butterfly"}};
    for (auto& kd : kinds)
        for (u64 n : ns)
            for (u64 stride : {1ull, 4ull, 64ull, 1000ull})
                for (int down = 0; down < 2; down++) {
                    if (kd.k != Order::STRIDE && stride != 1)
                        continue;
                    Order o;
                    o.init(kd.k, n, stride, 12345, 0);
                    std::vector<u8> seen(n, 0);
                    u64 dup = 0, oob = 0;
                    for (u64 q = 0; q < n; q++) {
                        u64 p = o.pos(q, down != 0);
                        if (p >= n) {
                            oob++;
                            continue;
                        }
                        if (seen[p]++)
                            dup++;
                    }
                    CHECK_MESSAGE((!dup && !oob), "order=" << kd.name << " n=" << (unsigned long long)n
                                                           << " stride=" << (unsigned long long)stride
                                                           << " down=" << down << " dup=" << (unsigned long long)dup
                                                           << " out-of-range=" << (unsigned long long)oob);
                }
}
