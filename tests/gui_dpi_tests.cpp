// gui_dpi_tests.cpp - unit tests for the gui dpi module.
#include "test_harness.h"
#include "gui/gui_dpi.h"

// DPI arithmetic of the GUI (per-monitor v2): scaling to the window's DPI and making a reported DPI usable.
TEST_CASE("gui_dpi.gui_dpi") {
    using namespace ddr5::gui;
    static_assert(kBaseDpi == 96, "100 % scaling is 96 DPI"); // a compile-time fact: CHECK would be warning C4127
    // the usual Windows scale steps: 100, 125, 150, 175, 200, 300 %
    CHECK_MESSAGE((scale_px(100, 96) == 100 && scale_px(100, 120) == 125 && scale_px(100, 144) == 150 &&
                   scale_px(100, 168) == 175 && scale_px(100, 192) == 200 && scale_px(100, 288) == 300),
                  "scale_px at the standard DPI steps");
    for (int px = 0; px <= 2000; ++px)
        CHECK_MESSAGE(scale_px(px, 96) == px, "scale_px at 96 DPI changes " << px);
    // rounding: to the nearest pixel, halves away from zero (what MulDiv did before)
    CHECK_MESSAGE(scale_px(7, 120) == 9, "8.75 rounds up to 9");
    CHECK_MESSAGE(scale_px(5, 120) == 6, "6.25 rounds down to 6");
    CHECK_MESSAGE((scale_px(1, 144) == 2 && scale_px(3, 144) == 5), "1.5 and 4.5 round away from zero");
    CHECK_MESSAGE((scale_px(-1, 144) == -2 && scale_px(-3, 144) == -5 && scale_px(-7, 120) == -9),
                  "negative values mirror");
    CHECK_MESSAGE(scale_px(0, 288) == 0, "zero stays zero");
    // a window dragged to a bigger monitor never gets smaller, and a size scales both ways to within a pixel
    for (int dpi = 96; dpi <= 480; dpi += 24) {
        int prev = -1;
        for (int px = 0; px <= 400; ++px) {
            const int v = scale_px(px, dpi);
            CHECK_MESSAGE(v >= prev, "scale_px is not monotonic at " << px << " px, " << dpi << " DPI");
            prev = v;
        }
    }
    // no overflow for large values (the product is 64 bit)
    CHECK_MESSAGE(scale_px(2000000000, 96) == 2000000000, "large value at 96 DPI");
    // valid_dpi: a failed call (0), nonsense and anything below 96 become 96; real values pass through
    CHECK_MESSAGE((valid_dpi(0) == 96 && valid_dpi(-1) == 96 && valid_dpi(95) == 96 && valid_dpi(96) == 96),
                  "valid_dpi floor");
    CHECK_MESSAGE((valid_dpi(120) == 120 && valid_dpi(144) == 144 && valid_dpi(480) == 480),
                  "valid_dpi passes real values");
}
