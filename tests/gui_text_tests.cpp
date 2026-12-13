// gui_text_tests.cpp - unit tests for the text conversions of the GUI (gui_text.h). The conversions call Win32, so
// there is something to test on Windows only.
#ifdef _WIN32
#include "test_harness.h"
#include <string>
#include "gui/gui_text.h"

TEST_CASE("gui_text.utf8_to_wide") {
    using namespace ddr5::gui;
    CHECK((utf8_to_wide("") == std::wstring()));
    CHECK((utf8_to_wide("abc 123") == std::wstring(L"abc 123")));
    CHECK((utf8_to_wide("\xC3\xA4\xE2\x82\xAC") == std::wstring(L"ä€"))); // two and three byte sequences
    CHECK((utf8_to_wide("a\xFF z") == std::wstring(L"a� z"))); // an invalid byte is replaced, the rest is kept
}

TEST_CASE("gui_text.duration_text") {
    using namespace ddr5::gui;
    CHECK((duration_text(0) == std::wstring(L"0:00:00:00")));
    CHECK((duration_text(90061) == std::wstring(L"1:01:01:01")));
}
#endif
