#pragma once
// Shared by every tests/*_tests.cpp: doctest (TEST_CASE, CHECK, CHECK_MESSAGE), the engine log the tests write to and
// two helpers for failure messages.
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

// For CHECK_MESSAGE: a number in hex, a wide string as text (a wchar_t* would print as a pointer).
inline std::string hex(unsigned long long v) {
    char buf[24];
    snprintf(buf, sizeof buf, "0x%llX", v);
    return buf;
}
inline std::string wtext(const wchar_t* w) {
    std::string s;
    for (; w && *w; w++)
        s += *w < 128 ? static_cast<char>(*w) : '?';
    return s;
}
