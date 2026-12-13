// Unit tests of the engine's pure logic (no memory is stressed). One tests/<module>_tests.cpp per source module.
#include "test_harness.h"

int g_fail = 0;
Logger test_log;

int main() {
    test_log.sink = [](const std::string& s) {
        printf("  (engine) %s", s.c_str());
    };
    run_order_tests();
    run_gen_tests();
    run_seed_tests();
    run_algo_tests();
    run_algo_opts_tests();
    run_suite_tests();
    run_flush_tests();
    run_cpu_check_tests();
    run_run_tests();
    run_run_parallel_tests();
    run_run_loops_tests();
    run_run_status_tests();
    run_fpu_tests();
    run_platform_tests();
    run_cpu_set_tests();
    run_sizing_tests();
    run_line_diff_tests();
    run_coverage_tests();
    run_start_guard_tests();
    run_stop_gate_tests();
    run_gui_layout_tests();
    run_gui_model_tests();
    run_gui_dpi_tests();
    if (g_fail) {
        printf("%d check(s) FAILED\n", g_fail);
        return 1;
    }
    puts("unit tests: all checks passed");
    return 0;
}
