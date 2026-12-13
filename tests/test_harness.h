#pragma once
// Shared by every tests/*_tests.cpp: CHECK, the failure counter and the engine log the tests write to.
#include <cstdio>
#include <string>
#include <vector>
#include "engine/log.h"
#include "engine/types.h"

using namespace ddr5;

// True when this program is built with ThreadSanitizer (Clang answers __has_feature; MSVC has no TSan).
#if defined(__has_feature)
#if __has_feature(thread_sanitizer)
constexpr bool kBuiltWithTsan = true;
#else
constexpr bool kBuiltWithTsan = false;
#endif
#else
constexpr bool kBuiltWithTsan = false;
#endif

extern int g_fail;      // number of failed checks (tests/main.cpp)
extern Logger test_log; // engine log of the tests (tests/main.cpp)
#define CHECK(cond, ...)                                                                                               \
    do {                                                                                                               \
        if (!(cond)) {                                                                                                 \
            ++g_fail;                                                                                                  \
            printf("FAIL %s:%d  %s  ", __FILE__, __LINE__, #cond);                                                     \
            printf(__VA_ARGS__);                                                                                       \
            printf("\n");                                                                                              \
        }                                                                                                              \
    } while (0)

// One entry point per tests/<module>_tests.cpp; each runs that module's tests.
void run_order_tests();
void run_gen_tests();
void run_seed_tests();
void run_algo_tests();
void run_algo_opts_tests();
void run_suite_tests();
void run_flush_tests();
void run_cpu_check_tests();
void run_run_tests();
void run_run_parallel_tests();
void run_run_loops_tests();
void run_run_status_tests();
void run_fpu_tests();
void run_platform_tests();
void run_cpu_set_tests();
void run_sizing_tests();
void run_line_diff_tests();
void run_coverage_tests();
void run_start_guard_tests();
void run_stop_gate_tests();
void run_gui_layout_tests();
void run_gui_model_tests();
void run_gui_dpi_tests();
