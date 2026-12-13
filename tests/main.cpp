// Unit tests of the engine's pure logic (no memory is stressed). One tests/<module>_tests.cpp per source module;
// the test cases register themselves (doctest). Options: --list-test-cases, -tc=<glob>, e.g. -tc='gen.*'.
#define DOCTEST_CONFIG_IMPLEMENT
#include "test_harness.h"

Logger test_log;

int main(int argc, char** argv) {
    test_log.sink = [](const std::string& s) {
        printf("  (engine) %s", s.c_str());
    };
    doctest::Context ctx(argc, argv);
    return ctx.run();
}
