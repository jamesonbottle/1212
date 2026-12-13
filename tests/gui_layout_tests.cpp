// gui_layout_tests.cpp - unit tests for the gui layout module.
#include "test_harness.h"
#include <cmath>
#include <vector>
#include "gui/gui_layout.h"

// The GUI's control table and rectangles (gui_layout.h): pure geometry, so it is checked here on every platform.
TEST_CASE("gui_layout.gui_layout") {
    using namespace ddr5::gui::layout;
    auto rect_at = [](const Result& res, int i) -> const Rect& {
        return res.rect[static_cast<std::size_t>(i)];
    };
    const Control* t = kControls;
    const int n = static_cast<int>(kControlCount);

    // Table rules: creation order is z-order and Tab order, so the tab strip is first and the rest is in reading order.
    CHECK_MESSAGE((n > 0 && t[0].kind == Kind::Tab), "the tab strip must be created first");
    int prevKey = -1;
    for (int i = 0; i < n; ++i) {
        const Control& c = t[i];
        if (i > 0) {
            CHECK_MESSAGE((c.page >= 0 && c.page < kPageCount), "control " << i << ": page " << c.page);
            const int key = c.page * 100000 + c.row * 100 + (c.kind == Kind::Group ? 0 : 1 + c.col);
            CHECK_MESSAGE(key >= prevKey, "control " << i << " is out of reading order (page " << c.page << " row "
                                                     << c.row << " col " << c.col << ")");
            prevKey = key;
        }
        CHECK_MESSAGE((c.id == 0 || c.id >= 100),
                      "control " << i << ": id " << c.id << " collides with the ids Windows gives dialog buttons");
        for (int j = i + 1; j < n; ++j)
            CHECK_MESSAGE((c.id == 0 || c.id != t[j].id), "controls " << i << " and " << j << " share id " << c.id);
        if (c.kind == Kind::Spin) {
            int b = -1;
            for (int j = 0; j < i; ++j)
                if (t[j].id == c.buddy && t[j].kind == Kind::Edit && t[j].page == c.page && t[j].row == c.row)
                    b = j;
            CHECK_MESSAGE(b >= 0, "spin " << c.id << ": its edit must be created before it, on the same row");
        }
    }
    for (int page = 0; page < kPageCount; ++page) {
        int lastRow = -1, groupEnd = -1;
        for (int i = 1; i < n; ++i)
            if (t[i].page == page)
                lastRow = std::max(lastRow, t[i].row);
        for (int row = 0; row <= lastRow; ++row) {
            bool any = false;
            for (int i = 1; i < n; ++i)
                if (t[i].page == page && t[i].row == row && t[i].kind != Kind::Group)
                    any = true;
            CHECK_MESSAGE(any, "page " << page << ": row " << row << " has no control");
        }
        for (int i = 1; i < n; ++i) {
            if (t[i].page != page || t[i].kind != Kind::Group)
                continue;
            CHECK_MESSAGE(t[i].row > groupEnd, "page " << page << ": group boxes overlap at row " << t[i].row);
            CHECK_MESSAGE((t[i].rowSpan >= 1 && t[i].row + t[i].rowSpan - 1 <= lastRow),
                          "page " << page << ": group at row " << t[i].row << " runs out");
            groupEnd = t[i].row + t[i].rowSpan - 1;
        }
    }

    // Dialog units: 4 horizontal units are one average character, 8 vertical units one text height.
    Metrics unit;
    CHECK_MESSAGE((dlu_x(4, unit) == unit.baseX && dlu_y(8, unit) == unit.baseY), "dialog unit conversion");
    CHECK_MESSAGE((mul_div(10, 6, 4) == 15 && mul_div(3, 6, 4) == 5 && mul_div(0, 6, 4) == 0), "mul_div rounding");

    // Geometry for a range of fonts (small to large text size / DPI).
    const int baseXs[] = {5, 6, 7, 9, 12};
    const int baseYs[] = {12, 15, 20, 30};
    for (const int bx : baseXs) {
        for (const int by : baseYs) {
            Metrics m;
            m.baseX = bx;
            m.baseY = by;
            m.tabStrip = by + 9;
            const int w = dlu_x(kClientWidth, m);
            const Result r = compute(t, kControlCount, w, m);
            CHECK_MESSAGE(static_cast<int>(r.rect.size()) == n, "one rectangle per control");
            if (static_cast<int>(r.rect.size()) != n)
                continue;
            // the height a control takes in its row (a combo box is measured closed, its open list is not in the way)
            auto closed_h = [&](int i) {
                return t[i].kind == Kind::Combo ? dlu_y(cell_dlu(Kind::Combo), m) : rect_at(r, i).h;
            };
            auto in_group = [&](int i, int g) {
                return t[g].kind == Kind::Group && t[g].page == t[i].page && t[i].row >= t[g].row &&
                       t[i].row < t[g].row + t[g].rowSpan;
            };
            for (int i = 0; i < n; ++i) {
                const Rect& a = rect_at(r, i);
                if (t[i].kind == Kind::Spin) {
                    CHECK_MESSAGE((a.w == 0 && a.h == 0), "spin " << t[i].id << " is placed by its buddy");
                    continue;
                }
                CHECK_MESSAGE((a.w > 0 && closed_h(i) > 0),
                              "bx=" << bx << " by=" << by << " control " << i << " has no size");
                CHECK_MESSAGE((a.x >= 0 && a.x + a.w <= w),
                              "bx=" << bx << " by=" << by << " control " << i << " leaves the window sideways");
                CHECK_MESSAGE((a.y >= 0 && a.y + closed_h(i) <= r.contentHeight),
                              "bx=" << bx << " by=" << by << " control " << i << " leaves the window");
                for (int g = 1; g < n; ++g) {
                    if (t[i].kind == Kind::Group || !in_group(i, g))
                        continue;
                    const Rect& b = rect_at(r, g);
                    CHECK_MESSAGE(
                        (a.x >= b.x && a.x + a.w <= b.x + b.w && a.y >= b.y && a.y + closed_h(i) <= b.y + b.h),
                        "bx=" << bx << " by=" << by << " control " << i << " is not inside its group box");
                }
                for (int j = i + 1; j < n; ++j) {
                    if (t[i].kind == Kind::Group || t[j].kind == Kind::Group || t[j].kind == Kind::Spin)
                        continue;
                    if (t[i].page >= 0 && t[j].page >= 0 && t[i].page != t[j].page)
                        continue; // the two pages share the same area; only one is shown
                    const Rect& b = rect_at(r, j);
                    const bool overlap =
                        a.x < b.x + b.w && b.x < a.x + a.w && a.y < b.y + closed_h(j) && b.y < a.y + closed_h(i);
                    CHECK_MESSAGE(!overlap,
                                  "bx=" << bx << " by=" << by << " controls " << i << " and " << j << " overlap");
                }
                if (t[i].kind == Kind::Edit) { // the label before a field sits level with it
                    const Rect& l = rect_at(r, i - 1);
                    CHECK_MESSAGE(t[i - 1].kind == Kind::Label, "an edit must follow its label in the table");
                    CHECK_MESSAGE(std::abs((l.y + l.h / 2) - (a.y + a.h / 2)) <= 1,
                                  "bx=" << bx << " by=" << by << " label of control " << i << " is not level");
                }
            }
        }
    }

    // The layout follows the font: twice the text size gives about twice the size, and a wider window only widens.
    Metrics m1, m2;
    m1.baseX = 6;
    m1.baseY = 15;
    m1.tabStrip = 24;
    m2.baseX = 12;
    m2.baseY = 30;
    m2.tabStrip = 48;
    const Result a1 = compute(t, kControlCount, dlu_x(kClientWidth, m1), m1);
    const Result a2 = compute(t, kControlCount, dlu_x(kClientWidth, m2), m2);
    CHECK_MESSAGE((a1.contentHeight > 0 && std::abs(a2.contentHeight - 2 * a1.contentHeight) <= 60),
                  "content height " << a1.contentHeight << " at 1x, " << a2.contentHeight << " at 2x");
    // The window is as tall as its tallest page. The Testing page sets that; a page that grows past it (the Output
    // page with its log line and buttons) would make the whole window taller, so it is held back.
    auto page_height = [&](int page) {
        std::vector<Control> only;
        for (int i = 0; i < n; ++i)
            if (t[i].kind == Kind::Tab || t[i].page == page)
                only.push_back(t[i]);
        return compute(only.data(), only.size(), dlu_x(kClientWidth, m1), m1).contentHeight;
    };
    CHECK_MESSAGE(page_height(3) <= page_height(0),
                  "Output page " << page_height(3) << " px, Testing page " << page_height(0) << " px");
    CHECK(a1.contentHeight == page_height(0));

    const Result wide = compute(t, kControlCount, dlu_x(kClientWidth, m1) + 100, m1);
    CHECK_MESSAGE(wide.contentHeight == a1.contentHeight, "a wider window must not change the height");
    for (int i = 1; i < n; ++i) {
        if (t[i].kind == Kind::Spin)
            continue;
        const int dw = rect_at(wide, i).w - rect_at(a1, i).w;
        const bool grows = t[i].kind == Kind::Group || t[i].colSpan >= 2 || t[i].col == 1;
        CHECK_MESSAGE(dw == (grows ? 100 : 0),
                      "control " << i << ": width changed by " << dw << " for 100 more pixels");
        CHECK_MESSAGE(rect_at(wide, i).y == rect_at(a1, i).y,
                      "control " << i << " moved vertically when the window got wider");
    }
}
