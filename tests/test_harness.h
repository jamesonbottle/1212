#pragma once
// Shared by every tests/*_tests.cpp: the doctest include, CHECK and the engine log the tests write to.
// Tests are DOCTEST_TEST_CASE("<module>.<name>") and register themselves; the short doctest macros are off so that
// CHECK can keep its printf-style message.
#define DOCTEST_CONFIG_NO_SHORT_MACRO_NAMES
#include <cstdarg>
#include <cstdio>
#include <string>
#include <vector>
#include "doctest/doctest.h"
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

extern Logger test_log; // engine log of the tests (tests/main.cpp)

// The message of a failed CHECK, printf-style.
#if defined(__clang__) || defined(__GNUC__)
__attribute__((format(printf, 1, 2)))
#endif
inline std::string
check_msg(const char* fmt, ...) {
    char buf[1024];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof buf, fmt, ap);
    va_end(ap);
    return buf;
}
// A failed CHECK is recorded and the test case goes on; the message is only built on failure. The extra
// parentheses make doctest take the condition as one bool (it cannot decompose && or ||).
#define CHECK(cond, ...) DOCTEST_CHECK_MESSAGE((cond), check_msg(__VA_ARGS__))
