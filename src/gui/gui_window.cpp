// gui_window.cpp - the main window: control creation, layout and message handling. The run itself is in gui_run.cpp.
// The controls come from the table in gui_layout.h (created in table order, which is their z-order and Tab order) and
// are moved to the rectangles that layout::compute() returns for the window's font; no pixel position is written here.
#include "gui/gui_window.h"
#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <cwchar>
#include <filesystem>
#include <fstream>
#include <string>
#include <type_traits>
#include <unordered_map>
#include <utility>
#include <vector>
#include "engine/coverage.h"
#include "gui/gui_dpi.h"
#include "gui/gui_layout.h"
#include "gui/gui_model.h"
#include "gui/gui_run.h"
#include "gui/gui_text.h"
#include "engine/platform.h"
#include "gui/stop_gate.h"

namespace ddr5::gui {

using layout::Control;
using layout::kControlCount;
using layout::kControls;
using layout::Kind;
using layout::Metrics;
using layout::Rect;
using layout::Result;

namespace {

const UINT kRunDone = WM_APP + 1; // the worker is done; lParam = RunDone*, owned by the receiver
const UINT_PTR kTimerId = 1;
const UINT_PTR kSelftestTimerId = 2;
constexpr u64 kSelftestRunMs = 5000;     // the run is stopped after this long
constexpr u64 kSelftestLimitMs = 120000; // the whole smoke test; then the program is ended
// How long the end of the Windows session is held for the run to stop; Windows itself complains after 5 seconds.
constexpr std::chrono::milliseconds kSessionEndWait{4000};
const COLORREF kErrorRed = RGB(200, 0, 0); // the one custom colour: the error count while it is above zero

// A font the window created and has to delete.
struct FontDeleter {
    using pointer = HFONT;
    void operator()(HFONT f) const { DeleteObject(f); }
};
using Font = std::unique_ptr<std::remove_pointer_t<HFONT>, FontDeleter>;

// The value of an environment variable, empty when it is not set.
std::wstring env_value(const wchar_t* name) {
    const DWORD n = GetEnvironmentVariableW(name, nullptr, 0); // the size with the terminating NUL; 0: not set
    if (n == 0)
        return std::wstring();
    std::wstring v(n, L'\0');
    const DWORD got = GetEnvironmentVariableW(name, v.data(), n);
    if (got == 0 || got >= n) // gone, or longer than it was a moment ago
        return std::wstring();
    v.resize(got);
    return v;
}

// The log goes to %LOCALAPPDATA%\ddr5ramtest\ (not next to the exe, which may be in a read-only folder); the temp
// folder is the fallback. The folders are Windows' to name; make_log_paths (gui_log.h) builds the two paths.
LogPaths log_paths() {
    wchar_t tp[MAX_PATH + 1];
    const DWORD n = GetTempPathW(MAX_PATH, tp);
    return make_log_paths(env_value(L"LOCALAPPDATA"), n && n <= MAX_PATH ? std::wstring(tp, n) : std::wstring());
}

// Whether the process token holds "Lock pages in memory" (enabled or not: the engine enables it when it allocates).
// The GUI only reports it; it asks for no elevation.
LargePageSupport query_large_page_support() {
    if (GetLargePageMinimum() == 0)
        return LargePageSupport::Unsupported;
    LUID wanted{};
    HANDLE raw = nullptr;
    if (!LookupPrivilegeValueW(nullptr, L"SeLockMemoryPrivilege", &wanted) ||
        !OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &raw))
        return LargePageSupport::NoPrivilege;
    const std::unique_ptr<void, decltype(&CloseHandle)> token(raw, &CloseHandle);
    DWORD size = 0;
    GetTokenInformation(raw, TokenPrivileges, nullptr, 0, &size); // fails, and says how much room it needs
    std::vector<DWORD> buffer(size / sizeof(DWORD) + 1);          // DWORD: the alignment TOKEN_PRIVILEGES needs
    if (!size || !GetTokenInformation(raw, TokenPrivileges, buffer.data(), size, &size))
        return LargePageSupport::NoPrivilege;
    const auto* held = reinterpret_cast<const TOKEN_PRIVILEGES*>(buffer.data());
    for (DWORD i = 0; i < held->PrivilegeCount; ++i) {
        const LUID& id = held->Privileges[i].Luid;
        if (id.LowPart == wanted.LowPart && id.HighPart == wanted.HighPart)
            return LargePageSupport::Available;
    }
    return LargePageSupport::NoPrivilege;
}

SystemInfo query_system() {
    MEMORYSTATUSEX m{};
    m.dwLength = sizeof m;
    GlobalMemoryStatusEx(&m);
    SystemInfo s;
    s.cpus = std::max(1, plat::ncpu());
    s.totalMB = m.ullTotalPhys >> 20;
    s.availPhys = m.ullAvailPhys;
    s.availCommit = m.ullAvailPageFile;
    return s;
}

// The whole text of a field, however long (a pasted text is not cut: it is judged as it is).
std::wstring read_text(HWND edit) {
    const int n = GetWindowTextLengthW(edit);
    if (n <= 0)
        return std::wstring();
    std::wstring s(static_cast<size_t>(n) + 1, L'\0');
    const int got = GetWindowTextW(edit, s.data(), n + 1);
    s.resize(got > 0 ? static_cast<size_t>(got) : 0);
    return s;
}
bool is_checked(HWND box) {
    return SendMessageW(box, BM_GETCHECK, 0, 0) == BST_CHECKED;
}
int selected_index(HWND combo) {
    return static_cast<int>(SendMessageW(combo, CB_GETCURSEL, 0, 0));
}

// Windows high-contrast mode: the system colours are the whole look, so no custom colour is used then.
bool query_high_contrast() {
    HIGHCONTRASTW hc{};
    hc.cbSize = sizeof hc;
    return SystemParametersInfoW(SPI_GETHIGHCONTRAST, sizeof hc, &hc, 0) && (hc.dwFlags & HCF_HIGHCONTRASTON) != 0;
}

// The caption colour is polish: when any call fails it is ignored (attributes 34 to 36 need Windows 11). In
// high-contrast mode the system's own colours are restored. dwmapi is loaded from System32 by hand: an import would be
// resolved before SetDefaultDllDirectories runs, so from the program's own folder first.
void apply_caption_style(HWND h, bool highContrast) {
    HMODULE dwm = LoadLibraryExW(L"dwmapi.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (!dwm)
        return; // System32 only: no DLL search-order hijack
    using Fn = HRESULT(WINAPI*)(HWND, DWORD, LPCVOID, DWORD);
    Fn f = reinterpret_cast<Fn>(reinterpret_cast<void*>(GetProcAddress(dwm, "DwmSetWindowAttribute")));
    if (f) {
        const COLORREF systemColor = 0xFFFFFFFF; // DWMWA_COLOR_DEFAULT
        const COLORREF cap = highContrast ? systemColor : RGB(128, 0, 0);
        const COLORREF txt = highContrast ? systemColor : RGB(255, 255, 255);
        const COLORREF brd = cap;
        f(h, 35, &cap, sizeof cap);
        f(h, 36, &txt, sizeof txt);
        f(h, 34, &brd, sizeof brd);
    }
    FreeLibrary(dwm);
}

} // namespace

// All the state of the window. Only the UI thread touches it (the worker only posts kRunDone).
struct MainWindow::Impl {
    HINSTANCE inst = nullptr;
    HWND wnd = nullptr, tab = nullptr;
    Font ownedFont, ownedBigFont;
    LOGFONTW fontSpec{};                     // the system's message font the fonts were made from
    HFONT font = nullptr, fontBig = nullptr; // in use: the owned ones, or a stock font when CreateFont failed
    int dpi = 96;
    Metrics metrics;           // dialog base units of `font` and the height of the tab strip (layout input)
    bool built = false;        // every control exists: WM_SIZE may lay them out
    bool highContrast = false; // Windows high-contrast mode is on
    HWND lastFocus = nullptr;  // the control that had the focus when the window was deactivated
    std::vector<HWND> hwnds;   // parallel to kControls
    std::vector<HWND> pages[layout::kPageCount];
    HWND hTotal = nullptr, hFree = nullptr, hMB = nullptr, hMBud = nullptr, hThr = nullptr, hThrUd = nullptr,
         hBeep = nullptr, hStopErr = nullptr, hDur = nullptr, hCov = nullptr, hErr = nullptr, hTest = nullptr,
         hStart = nullptr, hCache = nullptr, hRng = nullptr, hSet = nullptr, hFpu = nullptr, hMbHint = nullptr,
         hThrHint = nullptr, hUnlocked = nullptr, hLoops = nullptr, hMinutes = nullptr, hCover = nullptr,
         hMaxLog = nullptr, hLimitHint = nullptr, hTested = nullptr, hLocked = nullptr, hLargePages = nullptr,
         hOutput = nullptr, hCopy = nullptr, hLogPath = nullptr;
    std::filesystem::path logFile; // the file the log line names and the Open buttons use (empty: there is none)
    LogPlace logPlaceShown = LogPlace::None;
    bool limitsFlagged = false; // the Limits tab shows that a field on it needs fixing
    bool selftest = false;      // hidden smoke test: no message boxes, ends by itself
    int selftestStep = 0;
    u64 selftestStart = 0;
    int exitCode = 0;    // what PostQuitMessage gets
    HWND tips = nullptr; // the tooltip control (none: the window works without tooltips)
    std::vector<HWND> lockWhileRunning;
    GuiRun run;
    double endT = 0;
    u64 lastErr = 0;
    bool stopRequested = false;
    bool slept = false;                    // the computer slept during the current or last run
    u64 lastTick = 0;                      // GetTickCount64 of the last timer tick (it counts time asleep)
    bool formOk = true;                    // every field is valid (Start is enabled only then)
    bool shutdownBlocked = false;          // a shutdown block reason is set (only while a run is going)
    RunOutcome outcome = RunOutcome::None; // of the last run
    u64 shownOutput = 0;                   // GuiRun::output_version() of the text in the Output box
    StopGate gate;                         // Stop / close rules (stop_gate.h)
    bool mbAuto = true, setting = true;
    std::unordered_map<HWND, std::wstring> shown;   // last text per control, to avoid flicker
    std::unordered_map<HWND, std::wstring> tipText; // the tooltip each field has now
    u64 totalMB = 0;
    LargePageSupport largePageSupport = LargePageSupport::Available; // read once in build_ui

    HWND item(int id) const { return GetDlgItem(wnd, id); }

    // Text that changes often (time, pages, errors) goes through here: a control is only touched when its text is
    // different, so it does not flicker.
    void set_text(HWND h, const std::wstring& t) {
        if (!h)
            return;
        auto& cur = shown[h];
        if (cur == t)
            return;
        cur = t;
        SetWindowTextW(h, t.c_str());
    }

    // The message font of the system (usually Segoe UI 9 pt) at this DPI; all zero when the system gives nothing.
    LOGFONTW message_font_spec() const {
        LOGFONTW lf{};
        NONCLIENTMETRICSW ncm{};
        ncm.cbSize = sizeof ncm;
        if (SystemParametersInfoForDpi(SPI_GETNONCLIENTMETRICS, sizeof ncm, &ncm, 0, static_cast<UINT>(dpi)))
            lf = ncm.lfMessageFont;
        else if (GetObjectW(GetStockObject(DEFAULT_GUI_FONT), sizeof lf, &lf) == 0)
            lf = LOGFONTW{};
        return lf;
    }

    // That font, or a larger one derived from it for the Start button; the stock GUI font when none can be made.
    HFONT make_font(Font& owner, bool big) {
        fontSpec = message_font_spec();
        LOGFONTW lf = fontSpec;
        if (lf.lfHeight == 0)
            return static_cast<HFONT>(GetStockObject(DEFAULT_GUI_FONT));
        if (big)
            lf.lfHeight = MulDiv(lf.lfHeight, 11, 9); // 9 pt -> 11 pt (the height is negative: character height)
        owner.reset(CreateFontIndirectW(&lf));
        if (owner)
            return owner.get();
        return static_cast<HFONT>(GetStockObject(DEFAULT_GUI_FONT));
    }

    // The tab control is only the strip of tabs. Its height is what the display area starts at, measured at the size it
    // is created with (scaled to the current DPI) and with the current font.
    void measure_tab_strip() {
        RECT strip{0, 0, scale_px(200, dpi), scale_px(100, dpi)};
        TabCtrl_AdjustRect(tab, FALSE, &strip);
        metrics.tabStrip = strip.top > 0 ? strip.top : layout::dlu_y(14, metrics);
    }

    // The window moved to a monitor with another DPI (or the first fonts are made): new fonts for the new DPI go to
    // every control, then the measures that depend on the font are taken again. The old fonts are deleted only after
    // no control uses them any more.
    void apply_fonts() {
        Font newFont, newBig;
        font = make_font(newFont, false);
        fontBig = make_font(newBig, true);
        for (size_t i = 0; i < hwnds.size(); ++i)
            if (hwnds[i])
                SendMessageW(hwnds[i], WM_SETFONT,
                             reinterpret_cast<WPARAM>(kControls[i].kind == Kind::Button ? fontBig : font), TRUE);
        ownedFont = std::move(newFont);
        ownedBigFont = std::move(newBig);
        measure_font();
        measure_tab_strip();
    }

    // Dialog base units of the window font: the average character width and the text height, measured the way
    // Windows documents it (MapDialogRect does the same for dialogs).
    void measure_font() {
        const LONG sys = GetDialogBaseUnits(); // fallback: the system font's units
        int baseX = LOWORD(sys), baseY = HIWORD(sys);
        if (HDC dc = GetDC(wnd)) {
            HGDIOBJ old = SelectObject(dc, font);
            const wchar_t alphabet[] = L"abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ";
            TEXTMETRICW tm{};
            SIZE sz{};
            if (GetTextMetricsW(dc, &tm) && GetTextExtentPoint32W(dc, alphabet, 52, &sz)) {
                const int x = (sz.cx / 26 + 1) / 2, y = tm.tmHeight;
                if (x >= 1 && y >= 1) {
                    baseX = x;
                    baseY = y;
                }
            }
            if (old)
                SelectObject(dc, old);
            ReleaseDC(wnd, dc);
        }
        metrics.baseX = std::max(baseX, 1);
        metrics.baseY = std::max(baseY, 1);
    }

    // One control of the table. Group boxes and the first control of each block carry WS_GROUP, fields carry
    // WS_TABSTOP; none carries WS_CLIPSIBLINGS (a group box lies over its contents and would hide them). Labels with a
    // fixed caption keep the & of their mnemonic; text that changes has SS_NOPREFIX, so an & in it is just a character.
    HWND create_one(const Control& c) {
        const wchar_t* cls = L"STATIC";
        DWORD style = WS_CHILD | WS_VISIBLE, ex = 0;
        int w = 0, h = 0; // the real rectangle comes from the layout; the tab control needs a size to measure itself
        switch (c.kind) {
        case Kind::Tab:
            cls = WC_TABCONTROLW;
            style |= WS_GROUP | WS_TABSTOP;
            w = scale_px(200, dpi);
            h = scale_px(100, dpi);
            break;
        case Kind::Group:
            cls = L"BUTTON";
            style |= BS_GROUPBOX | WS_GROUP;
            break;
        case Kind::Label:
            style |= SS_LEFT;
            break;
        case Kind::Value:
            style |= SS_RIGHT | SS_NOPREFIX;
            break;
        case Kind::Status:
            style |= SS_LEFT | SS_ENDELLIPSIS | SS_NOPREFIX;
            break;
        case Kind::Message:
            style |= SS_LEFT | SS_NOPREFIX;
            break;
        case Kind::Log:
            cls = L"EDIT";
            style |= ES_MULTILINE | ES_READONLY | ES_AUTOVSCROLL | WS_VSCROLL | WS_TABSTOP | WS_GROUP;
            ex = WS_EX_CLIENTEDGE;
            break;
        case Kind::PushButton:
            cls = L"BUTTON";
            style |= BS_PUSHBUTTON | WS_TABSTOP | WS_GROUP;
            break;
        case Kind::Edit:
            cls = L"EDIT";
            style |= ES_NUMBER | ES_RIGHT | ES_AUTOHSCROLL | WS_TABSTOP;
            ex = WS_EX_CLIENTEDGE;
            break;
        case Kind::Spin:
            cls = UPDOWN_CLASSW;
            style |= UDS_SETBUDDYINT | UDS_ALIGNRIGHT | UDS_ARROWKEYS | UDS_NOTHOUSANDS; // not a tab stop: its edit is
            break;
        case Kind::Check:
            cls = L"BUTTON";
            style |= BS_AUTOCHECKBOX | WS_TABSTOP;
            break;
        case Kind::Combo:
            cls = L"COMBOBOX";
            style |= CBS_DROPDOWNLIST | WS_VSCROLL | WS_TABSTOP;
            break;
        case Kind::Button:
            cls = L"BUTTON";
            style |= BS_DEFPUSHBUTTON | WS_TABSTOP | WS_GROUP; // Enter presses it (DM_GETDEFID below)
            break;
        case Kind::Note:
        case Kind::Path:
        case Kind::Caution:
            style |= SS_LEFT | SS_NOPREFIX;
            break;
        }
        HWND ctl = CreateWindowExW(ex, cls, c.text ? c.text : L"", style, 0, 0, w, h, wnd,
                                   reinterpret_cast<HMENU>(static_cast<INT_PTR>(c.id)), inst, nullptr);
        if (ctl)
            SendMessageW(ctl, WM_SETFONT, reinterpret_cast<WPARAM>(c.kind == Kind::Button ? fontBig : font), TRUE);
        return ctl;
    }

    void show_page(int sel) {
        for (int p = 0; p < layout::kPageCount; p++)
            for (HWND h : pages[p])
                ShowWindow(h, p == sel ? SW_SHOW : SW_HIDE);
        RedrawWindow(wnd, nullptr, nullptr, RDW_INVALIDATE | RDW_ERASE | RDW_ALLCHILDREN);
    }

    // Moves every control to the rectangle the layout gives for the current client size, all in one pass
    // (DeferWindowPos) so nothing flickers. Also the answer to WM_SIZE: a resizable window is a small change away.
    void relayout() {
        if (!built)
            return;
        RECT rc{};
        if (!GetClientRect(wnd, &rc))
            return;
        const Result r = layout::compute(kControls, kControlCount, rc.right - rc.left, metrics);
        const UINT flags = SWP_NOZORDER | SWP_NOACTIVATE;
        HDWP dwp = BeginDeferWindowPos(static_cast<int>(kControlCount));
        bool ok = dwp != nullptr;
        for (size_t i = 0; i < kControlCount && ok; ++i) {
            if (kControls[i].kind == Kind::Spin)
                continue; // follows its edit
            const Rect& q = r.rect[i];
            dwp = DeferWindowPos(dwp, hwnds[i], nullptr, q.x, q.y, q.w, q.h, flags);
            ok = dwp != nullptr;
        }
        if (ok)
            ok = EndDeferWindowPos(dwp) != FALSE;
        if (!ok) { // the batch failed: move the controls one by one
            for (size_t i = 0; i < kControlCount; ++i) {
                if (kControls[i].kind == Kind::Spin)
                    continue;
                const Rect& q = r.rect[i];
                SetWindowPos(hwnds[i], nullptr, q.x, q.y, q.w, q.h, flags);
            }
        }
        // An up-down control sits at the right edge of its buddy; attach it again now that the buddy has moved.
        for (size_t i = 0; i < kControlCount; ++i)
            if (kControls[i].kind == Kind::Spin)
                SendMessageW(hwnds[i], UDM_SETBUDDY, reinterpret_cast<WPARAM>(item(kControls[i].buddy)), 0);
        if (hLogPath)
            write_log_line(); // the width or the font may have changed
    }

    // Sizes the window so that its client area is exactly what the layout needs at the current DPI (the frame is
    // computed for that DPI too). With `corner` the window's top-left goes there (the corner Windows suggests in
    // WM_DPICHANGED, so the window stays on the monitor it was dragged to); without it the window is centred in the
    // work area of the monitor it is on.
    bool fit_window(const POINT* corner = nullptr) {
        const int clientW = layout::dlu_x(layout::kClientWidth, metrics);
        const Result r = layout::compute(kControls, kControlCount, clientW, metrics);
        const DWORD style = static_cast<DWORD>(GetWindowLongPtrW(wnd, GWL_STYLE));
        const DWORD ex = static_cast<DWORD>(GetWindowLongPtrW(wnd, GWL_EXSTYLE));
        RECT rc{0, 0, clientW, r.contentHeight};
        if (!AdjustWindowRectExForDpi(&rc, style, FALSE, ex, static_cast<UINT>(dpi)))
            return false;
        const int width = rc.right - rc.left, height = rc.bottom - rc.top;
        int x = 0, y = 0;
        if (corner) {
            x = corner->x;
            y = corner->y;
        } else {
            RECT area{0, 0, GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN)}; // fallback: primary screen
            MONITORINFO mi{};
            mi.cbSize = sizeof mi;
            if (GetMonitorInfoW(MonitorFromWindow(wnd, MONITOR_DEFAULTTONEAREST), &mi))
                area = mi.rcWork;
            x = area.left + (area.right - area.left - width) / 2;
            y = area.top + (area.bottom - area.top - height) / 3;
        }
        return SetWindowPos(wnd, nullptr, x, y, width, height, SWP_NOZORDER | SWP_NOACTIVATE) != FALSE;
    }

    // WM_DPICHANGED: the window is now on a monitor with another DPI. Fonts are made again for it, the window is
    // resized for the layout at the new DPI (its top-left is the corner Windows suggests), and every control is moved.
    void on_dpi_changed(int newDpi, const RECT* suggested) {
        dpi = newDpi;
        if (!built)
            return; // still in WM_CREATE: build_ui reads the DPI itself
        POINT corner{};
        if (suggested) {
            corner.x = suggested->left;
            corner.y = suggested->top;
        }
        refit(suggested ? &corner : nullptr);
    }

    // New fonts for every control, and the window sized and laid out for them, its top-left at `corner` if given.
    void refit(const POINT* corner) {
        apply_fonts();
        // When fit_window fails the window keeps its size; the controls are laid out for the new font in any case. The
        // layout is also run here because an unchanged window size sends no WM_SIZE, while the fonts did change.
        fit_window(corner);
        relayout();
        RedrawWindow(wnd, nullptr, nullptr, RDW_INVALIDATE | RDW_ALLCHILDREN | RDW_UPDATENOW);
    }

    // A theme, contrast or text setting changed. The fonts are made again only when the message font really changed
    // (this message comes for many unrelated settings).
    void on_setting_change() {
        highContrast = query_high_contrast();
        if (!built)
            return;
        apply_caption_style(wnd, highContrast);
        InvalidateRect(hErr, nullptr, TRUE);
        const LOGFONTW now = message_font_spec();
        if (now.lfHeight == fontSpec.lfHeight && now.lfWeight == fontSpec.lfWeight &&
            std::wcscmp(now.lfFaceName, fontSpec.lfFaceName) == 0)
            return;
        RECT rc{};
        if (IsIconic(wnd) || !GetWindowRect(wnd, &rc))
            refit(nullptr);
        else {
            const POINT corner{rc.left, rc.top};
            refit(&corner);
        }
    }

    // The computer slept during the run: said once, in the log, the output and the final status.
    void mark_slept() {
        if (!run.busy() || slept)
            return;
        slept = true;
        run.note(kLogSlept);
    }

    // The run's counters, read once for everything that is shown from them.
    Run::Status snapshot() const { return run.has_run() ? run.status() : Run::Status{}; }

    DoneInfo done_info() const {
        DoneInfo d;
        d.errors = run.error_count();
        d.logFailed = run.log_failed();
        d.stopRequested = stopRequested;
        d.slept = slept;
        d.logPlace = run.log_place();
        return d;
    }

    // Start/Stop, the locked fields and the status line all follow from the state (ui_view in gui_model.h).
    void apply_view() { apply_view(snapshot()); }

    void apply_view(const Run::Status& st) {
        UiInput in;
        in.state = ui_state(gate.running(), gate.stopping(), st.tStart > 0, outcome);
        in.formOk = formOk;
        in.forceOffered = gate.force_offered();
        in.closing = gate.closing();
        in.outcome = outcome;
        in.done = done_info();
        in.testName = utf8_to_wide(st.label);
        const UiView v = ui_view(in);
        for (HWND h : lockWhileRunning)
            EnableWindow(h, v.fieldsEnabled);
        set_text(hStart, v.startText);
        EnableWindow(hStart, v.startEnabled);
        set_text(hTest, v.status);
    }

    // The engine's text in the Output box, newest line in view. While the user has the box focused during a run it is
    // left alone, so a selection is not lost under their hands.
    void update_output() {
        const u64 version = run.output_version();
        if (version == shownOutput || (run.busy() && GetFocus() == hOutput))
            return;
        shownOutput = version;
        const std::wstring text = to_crlf(utf8_to_wide(run.output()));
        SetWindowTextW(hOutput, text.c_str());
        SendMessageW(hOutput, EM_SETSEL, text.size(), static_cast<LPARAM>(text.size()));
        SendMessageW(hOutput, EM_SCROLLCARET, 0, 0);
        EnableWindow(hCopy, !text.empty());
    }

    // The status values and the engine's text, as plain text on the clipboard.
    void copy_result() {
        ResultFields f;
        f.status = read_text(hTest);
        f.memory = {read_text(hTested), read_text(hLocked), read_text(hLargePages)};
        f.duration = read_text(hDur);
        f.pages = read_text(hCov);
        f.errors = read_text(hErr);
        const std::wstring text = result_text(f, utf8_to_wide(run.output()));
        const size_t bytes = (text.size() + 1) * sizeof(wchar_t);
        bool ok = false;
        if (OpenClipboard(wnd)) {
            if (HGLOBAL mem = EmptyClipboard() ? GlobalAlloc(GMEM_MOVEABLE, bytes) : nullptr) {
                if (void* to = GlobalLock(mem)) {
                    std::memcpy(to, text.c_str(), bytes);
                    GlobalUnlock(mem);
                    ok = SetClipboardData(CF_UNICODETEXT, mem) != nullptr; // the system owns mem then
                }
                if (!ok)
                    GlobalFree(mem);
            }
            CloseClipboard();
        }
        if (!ok)
            MessageBoxW(wnd, kCopyFailed, kAppTitle, MB_OK | MB_ICONWARNING);
    }

    // The line on the Output page that names the log file, and the file the two Open buttons work on. Before the first
    // test it is where the log will go; a test that starts says where it really went (the usual folder may not work).
    void show_log_file(LogPlace place, const std::filesystem::path& file) {
        logFile = file;
        logPlaceShown = place;
        write_log_line();
    }

    // The log line with the path wrapped to the control's width in the window font (again after every layout).
    void write_log_line() {
        std::wstring path = logFile.wstring();
        RECT rc{};
        HDC dc = GetClientRect(hLogPath, &rc) && rc.right > 0 ? GetDC(hLogPath) : nullptr;
        if (dc) {
            HGDIOBJ old = SelectObject(dc, font);
            path = wrap_path(path, [&](std::wstring_view part) {
                SIZE size{};
                return !GetTextExtentPoint32W(dc, part.data(), static_cast<int>(part.size()), &size) ||
                       size.cx <= rc.right;
            });
            if (old)
                SelectObject(dc, old);
            ReleaseDC(hLogPath, dc);
        }
        set_text(hLogPath, log_file_line(logPlaceShown, path));
    }

    // Opens a file or folder the way a double click does, and says whether Windows did it. A .log file may have no
    // program of its own; Notepad is tried then.
    bool shell_open(const std::wstring& target, bool isFile) {
        SHELLEXECUTEINFOW sei{};
        sei.cbSize = sizeof sei;
        sei.fMask = SEE_MASK_NOASYNC | SEE_MASK_FLAG_NO_UI; // no COM here, so no asynchronous start; errors are ours
        sei.hwnd = wnd;
        sei.lpVerb = L"open";
        sei.lpFile = target.c_str();
        sei.nShow = SW_SHOWNORMAL;
        if (ShellExecuteExW(&sei))
            return true;
        const DWORD err = GetLastError();
        const bool noProgram = err == ERROR_NO_ASSOCIATION || reinterpret_cast<INT_PTR>(sei.hInstApp) == SE_ERR_NOASSOC;
        if (!isFile || !noProgram)
            return false;
        const std::wstring quoted = L"\"" + target + L"\"";
        SHELLEXECUTEINFOW notepad = sei;
        notepad.lpFile = L"notepad.exe";
        notepad.lpParameters = quoted.c_str();
        return ShellExecuteExW(&notepad) != FALSE;
    }

    void open_log_file() {
        std::error_code ec;
        if (logFile.empty() || !std::filesystem::is_regular_file(logFile, ec)) {
            MessageBoxW(wnd, kNoLogToOpen, kAppTitle, MB_OK | MB_ICONINFORMATION);
            return;
        }
        if (!shell_open(logFile.wstring(), true))
            MessageBoxW(wnd, kOpenFailed, kAppTitle, MB_OK | MB_ICONWARNING);
    }

    void open_log_folder() {
        std::error_code ec;
        const std::filesystem::path dir = logFile.parent_path();
        if (logFile.empty() || !std::filesystem::is_directory(dir, ec)) {
            MessageBoxW(wnd, kNoLogToOpen, kAppTitle, MB_OK | MB_ICONINFORMATION);
            return;
        }
        if (!shell_open(dir.wstring(), false))
            MessageBoxW(wnd, kOpenFailed, kAppTitle, MB_OK | MB_ICONWARNING);
    }

    FormValues read_form() const {
        FormValues f;
        f.threadsText = read_text(hThr);
        f.megabytesText = read_text(hMB);
        f.megabytesAuto = mbAuto;
        f.stopOnError = is_checked(hStopErr);
        f.cacheIndex = selected_index(hCache);
        f.rngIndex = selected_index(hRng);
        f.suiteIndex = selected_index(hSet);
        f.stressFpu = is_checked(hFpu);
        f.allowUnlocked = is_checked(hUnlocked);
        f.loopsText = read_text(hLoops);
        f.minutesText = read_text(hMinutes);
        f.coverageText = read_text(hCover);
        f.maxLogText = read_text(hMaxLog);
        return f;
    }

    // Fills the Megabytes field with the automatic size for the thread count in the Threads field.
    void apply_auto_mb() {
        const SystemInfo sys = query_system();
        const FormCheck c = validate_form(read_form(), sys); // runThreads: the typed count, or every CPU
        setting = true;
        SetWindowTextW(hMB, std::to_wstring(auto_megabytes(c.runThreads, sys.availPhys, sys.availCommit)).c_str());
        setting = false;
    }

    // Sets the tooltip of a field, adding it the first time. Tooltips are a help only: a failure is ignored.
    void set_tip(HWND field, const std::wstring& text) {
        if (!tips || !field)
            return;
        auto& cur = tipText[field];
        if (cur == text)
            return;
        const bool known = !cur.empty();
        cur = text;
        TOOLINFOW ti{};
        ti.cbSize = sizeof ti;
        ti.uFlags = TTF_IDISHWND | TTF_SUBCLASS;
        ti.hwnd = wnd;
        ti.uId = reinterpret_cast<UINT_PTR>(field);
        ti.lpszText = const_cast<LPWSTR>(cur.c_str()); // the control copies it
        SendMessageW(tips, known ? TTM_UPDATETIPTEXTW : TTM_ADDTOOLW, 0, reinterpret_cast<LPARAM>(&ti));
    }

    void update_tips(const FormCheck& c) {
        set_tip(hMB, field_tip(kTipMegabytes, c.megabytes));
        set_tip(hThr, field_tip(kTipThreads, c.threads));
        set_tip(hLoops, field_tip(kTipLoops, c.loops));
        set_tip(hMinutes, field_tip(kTipMinutes, c.minutes));
        set_tip(hCover, field_tip(kTipCoverage, c.coverage));
        set_tip(hMaxLog, field_tip(kTipMaxLog, c.maxLog));
    }

    // Flashes the taskbar button when the first errors of a run show up while the user is looking elsewhere.
    void flash_if_inactive() {
        if (GetForegroundWindow() == wnd)
            return;
        FLASHWINFO fi{};
        fi.cbSize = sizeof fi;
        fi.hwnd = wnd;
        fi.dwFlags = FLASHW_TRAY | FLASHW_TIMERNOFG; // until the window comes to the front
        FlashWindowEx(&fi);
    }

    // The two lines under the number fields, and Start: it is enabled only while both fields are valid. Nothing is
    // changed in the fields themselves. While a run is going the fields are locked and the free memory is the run's own
    // doing, so nothing is checked then.
    void update_inputs() {
        if (!built || run.busy())
            return;
        const SystemInfo sys = query_system();
        const FormCheck c = validate_form(read_form(), sys);
        set_text(hMbHint, megabytes_hint(c));
        set_text(hThrHint, threads_hint(c));
        set_text(hLimitHint, limits_hint(c));
        flag_limits_tab(!c.limits_ok());
        update_tips(c);
        formOk = c.ok();
    }

    // Start is on the Testing page, so a wrong field on the Limits page is also shown on the tab's caption.
    void flag_limits_tab(bool bad) {
        if (bad == limitsFlagged)
            return;
        limitsFlagged = bad;
        TCITEMW ti{};
        ti.mask = TCIF_TEXT;
        ti.pszText = const_cast<LPWSTR>(bad ? kTabLimitsError : kTabLimits);
        TabCtrl_SetItem(tab, 2, &ti);
    }

    // The control of the first field that is wrong, and the page it is on.
    HWND first_invalid(const FormCheck& c, int& page) const {
        page = 0;
        if (!c.megabytes.ok())
            return hMB;
        if (!c.threads.ok())
            return hThr;
        page = 2;
        if (!c.loops.ok())
            return hLoops;
        if (!c.minutes.ok())
            return hMinutes;
        if (!c.coverage.ok())
            return hCover;
        return hMaxLog;
    }

    void refresh() {
        const SystemInfo sys = query_system();
        totalMB = sys.totalMB;
        set_text(hTotal, std::to_wstring(sys.totalMB) + L" MB");
        set_text(hFree, std::to_wstring(sys.availPhys >> 20) + L" MB");
        update_inputs();
        update_output();
        if (gate.running())
            gate.tick(plat::now()); // may offer Force quit
        const Run::Status st = snapshot();
        show_run_values(st);
        apply_view(st);
    }

    // Memory, time, pages and errors of the current or last run.
    void show_run_values(const Run::Status& st) {
        const MemoryView mem = memory_view(st.regionBytes, st.locked, st.largePages, largePageSupport);
        set_text(hTested, mem.tested);
        set_text(hLocked, mem.locked);
        set_text(hLargePages, mem.largePages);
        double t = st.tStart > 0 ? (run.busy() ? plat::now() : endT) - st.tStart : 0;
        if (t < 0)
            t = 0;
        set_text(hDur, duration_text(static_cast<u64>(t)));
        // one decimal, never 100.0 early
        set_text(hCov, utf8_to_wide(percent_text(st.pagesCovered, st.pagesTotal)) + L" %");
        const u64 err = st.errors;
        set_text(hErr, errors_text(err));
        if (err != lastErr) {
            if (err > lastErr && is_checked(hBeep))
                MessageBeep(MB_ICONERROR);
            if (err > lastErr)
                flash_if_inactive();
            lastErr = err;
            InvalidateRect(hErr, nullptr, TRUE);
        }
    }

    // Writes the smoke test's verdict (and what the window said) to the temp folder and closes the window.
    void selftest_end(const std::string& failure) {
        const std::filesystem::path file = std::filesystem::path(env_value(L"TEMP")) / kSelftestFile;
        const auto utf8 = [](const std::wstring& s) {
            std::string r(static_cast<size_t>(WideCharToMultiByte(CP_UTF8, 0, s.c_str(), static_cast<int>(s.size()),
                                                                  nullptr, 0, nullptr, nullptr)),
                          '\0');
            WideCharToMultiByte(CP_UTF8, 0, s.c_str(), static_cast<int>(s.size()), r.data(), static_cast<int>(r.size()),
                                nullptr, nullptr);
            return r;
        };
        std::ofstream(file) << (failure.empty() ? "passed" : "FAILED: " + failure)
                            << "\nstatus: " << utf8(read_text(hTest)) << "\ntested: " << utf8(read_text(hTested))
                            << "\nlocked: " << utf8(read_text(hLocked)) << "\nerrors: " << utf8(read_text(hErr))
                            << "\n\n"
                            << run.output();
        exitCode = failure.empty() ? 0 : MainWindow::kExitSelftestFailed;
        KillTimer(wnd, kSelftestTimerId);
        DestroyWindow(wnd);
    }

    // One step of the smoke test, driven by its timer: fill the form, start, stop, check the window's texts.
    void selftest_tick() {
        const u64 now = GetTickCount64();
        if (selftestStep == 0) {
            // Tab order starts at the tab strip and goes on to the first field (nothing covers or reorders them)
            if (GetWindow(wnd, GW_CHILD) != tab || GetNextDlgTabItem(wnd, tab, FALSE) != hMB) {
                selftest_end("the tab order does not start with the tab strip and the Megabytes field");
                return;
            }
            SetWindowTextW(hMB, std::to_wstring(kSelftestMegabytes).c_str()); // EN_CHANGE: a typed size
            SendMessageW(hSet, CB_SETCURSEL, static_cast<WPARAM>(SuiteSet::Quick), 0);
            SendMessageW(hUnlocked, BM_SETCHECK, BST_CHECKED, 0); // a build machine may refuse to lock memory
            selftestStart = now;
            selftestStep = 1;
            SendMessageW(wnd, WM_COMMAND, MAKEWPARAM(ID_START, BN_CLICKED), reinterpret_cast<LPARAM>(hStart));
            return;
        }
        if (now - selftestStart >= kSelftestLimitMs) // a wedged run: joining it could hang for ever
            TerminateProcess(GetCurrentProcess(), MainWindow::kExitSelftestFailed);
        if (run.busy()) {
            if (selftestStep == 1 && now - selftestStart >= kSelftestRunMs) {
                selftestStep = 2;
                apply_gate(gate.on_stop_click(plat::now()));
            }
            return;
        }
        selftest_end(selftest_failure(read_text(hTest), read_text(hTested), read_text(hErr), !run.output().empty()));
    }

    // run.start() could not create the Run or its worker thread (docs/fix-list.md F2).
    void abort_start(const std::string& why) {
        outcome = RunOutcome::CouldNotStart;
        refresh();
        if (selftest)
            return;
        const std::wstring msg = std::wstring(kCouldNotStartPrefix) + ansi_to_wide(why) + kCouldNotStartSuffix;
        MessageBoxW(wnd, msg.c_str(), kAppTitle, MB_OK | MB_ICONWARNING);
    }

    void start_run() {
        if (run.busy())
            return;
        const SystemInfo sys = query_system();
        const FormValues form = read_form();
        const FormCheck check = validate_form(form, sys);
        if (!check.ok()) { // Start is disabled then; this is the way in that is left (a stale click, a key)
            update_inputs();
            apply_view();
            int page = 0;
            HWND bad = first_invalid(check, page);
            if (TabCtrl_GetCurSel(tab) != page) {
                TabCtrl_SetCurSel(tab, page);
                show_page(page);
            }
            SetFocus(bad);
            SendMessageW(bad, EM_SETSEL, 0, -1);
            return;
        }
        const Settings s = settings_from_form(form, sys);
        // show what will really run; the fields are not user input now, so EN_CHANGE is ignored
        setting = true;
        SetWindowTextW(hMB, std::to_wstring(s.megabytes).c_str());
        SetWindowTextW(hThr, std::to_wstring(s.threads).c_str());
        setting = false;

        const HWND target = wnd;
        std::string why;
        lastErr = 0;
        stopRequested = false;
        slept = false;
        lastTick = GetTickCount64();
        endT = 0;
        const auto post_done = [target](std::unique_ptr<RunDone>& done) {
            if (!PostMessageW(target, kRunDone, 0, reinterpret_cast<LPARAM>(done.get())))
                return false;                  // WM_TIMER picks it up
            static_cast<void>(done.release()); // the message owns it now
            return true;
        };
        const bool started = run.start(s, log_paths(), post_done, why);
        show_log_file(run.log_place(), run.log_path()); // the log is opened, or not, before the run is
        if (!started) {
            abort_start(why);
            return;
        }
        outcome = RunOutcome::None;
        gate.on_run_start();
        // Shown by Windows if stopping the run holds up a shutdown; when the call fails there is just no text.
        shutdownBlocked = ShutdownBlockReasonCreate(wnd, kShutdownReason) != FALSE;
        InvalidateRect(hErr, nullptr, TRUE);
        refresh();
    }

    void request_stop() {
        if (!run.busy() || !run.has_run())
            return;
        stopRequested = true;
        run.request_stop();
        apply_view();
    }

    void release_shutdown_block() {
        if (shutdownBlocked)
            ShutdownBlockReasonDestroy(wnd);
        shutdownBlocked = false;
    }

    // WM_ENDSESSION: logoff or shutdown is certain, and the process may be ended as soon as this returns. So the run is
    // stopped and given a few seconds to write its summary, and the log is closed. (Waiting is safe here: the worker
    // only posts messages.)
    void on_session_end() {
        if (!run.busy())
            return;
        run.note(kLogSessionEnd);
        apply_gate(gate.on_close(plat::now()));
        if (run.wait_ended(kSessionEndWait))
            run.close_log();
        else
            run.try_close_log(); // every write was flushed; a log that is busy is left as it is
        release_shutdown_block();
    }

    // The way out of a stop that does not finish (one long OS call, a wedged run)
    [[noreturn]] void force_exit() {
        run.try_close_log();
        TerminateProcess(GetCurrentProcess(), 1);
        std::abort();
    }

    // Carry out what the StopGate decided.
    void apply_gate(StopGate::Act a) {
        if (a == StopGate::Act::ForceExit)
            force_exit();
        if (a == StopGate::Act::RequestStop)
            request_stop();
        else if (a == StopGate::Act::CloseNow)
            DestroyWindow(wnd);
    }

    // The run reported its end (by message, or picked up by the timer when the message could not be posted).
    void handle_done(const RunDone& done) {
        const StopGate::Act a = gate.on_run_done();
        on_run_done(done, a == StopGate::Act::CloseNow);
        apply_gate(a);
    }

    void on_run_done(const RunDone& done, bool closing) {
        const std::string& last = done.lastMessage;
        run.finish(); // joins the worker, closes the log
        release_shutdown_block();
        endT = plat::now();
        outcome = outcome_of(done.exitCode, stopRequested);
        refresh();
        // A box only for "could not start"; everything else is in the status line and the Output box. None while the
        // user is closing the window.
        if (outcome != RunOutcome::CouldNotStart || closing || selftest)
            return;
        std::wstring msg = utf8_to_wide(last);
        if (refused_for_unlocked_memory(last))
            msg = kUnlockedRefused; // the engine's last line names a command line option
        else if (msg.empty())
            msg = kCouldNotStartPlain;
        MessageBoxW(wnd, msg.c_str(), kAppTitle, MB_OK | MB_ICONWARNING);
    }

    bool build_ui() {
        highContrast = query_high_contrast();
        largePageSupport = query_large_page_support();
        dpi = window_dpi(wnd); // the DPI of the monitor the window was created on (per-monitor v2)
        font = make_font(ownedFont, false);
        fontBig = make_font(ownedBigFont, true);
        measure_font();

        // Create every control in table order (this is the z-order and the Tab order), then move them all at once.
        hwnds.assign(kControlCount, nullptr);
        for (size_t i = 0; i < kControlCount; ++i) {
            hwnds[i] = create_one(kControls[i]);
            if (!hwnds[i])
                return false;
            if (kControls[i].page >= 0)
                pages[kControls[i].page].push_back(hwnds[i]);
            if (kControls[i].kind == Kind::Tab)
                tab = hwnds[i];
        }
        TCITEMW ti{};
        ti.mask = TCIF_TEXT;
        ti.pszText = const_cast<LPWSTR>(kTabTesting);
        if (TabCtrl_InsertItem(tab, 0, &ti) < 0)
            return false;
        ti.pszText = const_cast<LPWSTR>(kTabAdvanced);
        if (TabCtrl_InsertItem(tab, 1, &ti) < 0)
            return false;
        ti.pszText = const_cast<LPWSTR>(kTabLimits);
        if (TabCtrl_InsertItem(tab, 2, &ti) < 0)
            return false;
        ti.pszText = const_cast<LPWSTR>(kTabOutput);
        if (TabCtrl_InsertItem(tab, 3, &ti) < 0)
            return false;
        measure_tab_strip();

        hTotal = item(ID_TOTAL);
        hFree = item(ID_FREE);
        hMB = item(ID_MB);
        hMBud = item(ID_MBUD);
        hThr = item(ID_THR);
        hThrUd = item(ID_THRUD);
        hBeep = item(ID_BEEP);
        hStopErr = item(ID_STOPERR);
        hDur = item(ID_DUR);
        hCov = item(ID_COV);
        hErr = item(ID_ERR);
        hTest = item(ID_TEST);
        hStart = item(ID_START);
        hCache = item(ID_CACHE);
        hRng = item(ID_RNG);
        hSet = item(ID_SET);
        hFpu = item(ID_FPU);
        hMbHint = item(ID_MBHINT);
        hThrHint = item(ID_THRHINT);
        hUnlocked = item(ID_UNLOCKED);
        hLoops = item(ID_LOOPS);
        hMinutes = item(ID_MINUTES);
        hCover = item(ID_COVER);
        hMaxLog = item(ID_MAXLOG);
        hLimitHint = item(ID_LIMITHINT);
        hTested = item(ID_TESTED);
        hLocked = item(ID_LOCKED);
        hLargePages = item(ID_LARGEPAGES);
        hOutput = item(ID_OUTPUT);
        hCopy = item(ID_COPY);
        EnableWindow(hCopy, FALSE); // until a run has written something
        hLogPath = item(ID_LOGPATH);
        const LogPaths planned =
            log_paths(); // where the first log will go; a missing %LOCALAPPDATA% goes to the fallback
        if (!planned.primary.empty())
            show_log_file(LogPlace::Normal, planned.primary);
        else
            show_log_file(LogPlace::Temp, planned.fallback);

        SendMessageW(hBeep, BM_SETCHECK, BST_CHECKED, 0);
        SendMessageW(hStopErr, BM_SETCHECK, BST_CHECKED, 0);
        for (const wchar_t* t : kCacheItems)
            SendMessageW(hCache, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(t));
        for (const wchar_t* t : kRngItems)
            SendMessageW(hRng, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(t));
        for (const wchar_t* t : kSetItems)
            SendMessageW(hSet, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(t));
        SendMessageW(hCache, CB_SETCURSEL, 0, 0);
        SendMessageW(hRng, CB_SETCURSEL, 0, 0);
        SendMessageW(hSet, CB_SETCURSEL, 0, 0);

        // spin buttons: ranges, defaults, acceleration
        const SystemInfo sys = query_system();
        totalMB = sys.totalMB;
        const u64 freeMB = sys.availPhys >> 20;
        const u64 defMB = std::max<u64>(64, freeMB / 100 * 90);
        SendMessageW(hMBud, UDM_SETBUDDY, reinterpret_cast<WPARAM>(hMB), 0);
        SendMessageW(hMBud, UDM_SETRANGE32, static_cast<WPARAM>(kMinMegabytes),
                     static_cast<LPARAM>(max_manual_megabytes(sys)));
        SendMessageW(hMBud, UDM_SETPOS32, 0, static_cast<LPARAM>(defMB));
        UDACCEL acc[3] = {{0, 16}, {1, 128}, {3, 1024}};
        SendMessageW(hMBud, UDM_SETACCEL, 3, reinterpret_cast<LPARAM>(acc));
        SendMessageW(hThrUd, UDM_SETBUDDY, reinterpret_cast<WPARAM>(hThr), 0);
        SendMessageW(hThrUd, UDM_SETRANGE32, 1, sys.cpus);
        SendMessageW(hThrUd, UDM_SETPOS32, 0, sys.cpus);

        lockWhileRunning = {hMB,  hMBud, hThr,      hThrUd, hStopErr, hCache, hRng,
                            hSet, hFpu,  hUnlocked, hLoops, hMinutes, hCover, hMaxLog};
        tips = CreateWindowExW(WS_EX_TOPMOST, TOOLTIPS_CLASSW, nullptr, WS_POPUP | TTS_ALWAYSTIP | TTS_NOPREFIX, 0, 0,
                               0, 0, wnd, nullptr, inst, nullptr);
        if (tips)
            SendMessageW(tips, TTM_SETMAXTIPWIDTH, 0, scale_px(280, dpi)); // long texts wrap
        if (!fit_window())
            return false;
        built = true;
        relayout();
        show_page(0);
        refresh();
        apply_auto_mb();
        setting = false;
        return true;
    }

    // Gives the keyboard focus back to the control that had it (a window that is not a dialog does not do that by
    // itself), or to the tab strip, the first Tab stop, the first time.
    void restore_focus() {
        HWND target = lastFocus;
        if (!target || !IsWindowVisible(target) || !IsWindowEnabled(target))
            target = tab;
        SetFocus(target);
    }

    LRESULT handle(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
        switch (msg) {
        case WM_CREATE:
            if (!build_ui())
                return -1; // CreateWindowExW then fails and the program says so
            if (!SetTimer(h, kTimerId, 500, nullptr))
                return -1;
            if (selftest && !SetTimer(h, kSelftestTimerId, 200, nullptr))
                return -1;
            return 0;
        case WM_SIZE:
            if (wp != SIZE_MINIMIZED)
                relayout();
            return 0;
        case WM_DPICHANGED: // per-monitor v2: HIWORD(wp) is the new DPI, lp the rectangle Windows suggests
            on_dpi_changed(valid_dpi(HIWORD(wp)), reinterpret_cast<const RECT*>(lp));
            return 0;
        case WM_ACTIVATE: {
            const LRESULT r = DefWindowProcW(h, msg, wp, lp);
            if (LOWORD(wp) == WA_INACTIVE) {
                HWND f = GetFocus();
                if (f && IsChild(h, f))
                    lastFocus = f;
            } else if (built && HIWORD(wp) == 0) { // activated, not minimised
                restore_focus();
            }
            return r;
        }
        case DM_GETDEFID: // IsDialogMessage asks which button Enter presses: Start/Stop on the Testing page
            if (built && TabCtrl_GetCurSel(tab) == 0 && IsWindowEnabled(hStart))
                return static_cast<LRESULT>(MAKELONG(ID_START, DC_HASDEFID));
            return 0;
        case WM_TIMER:
            if (wp == kSelftestTimerId) {
                selftest_tick(); // may destroy the window
                return 0;
            }
            if (wp == kTimerId) {
                const u64 now = GetTickCount64();
                if (slept_between(lastTick, now))
                    mark_slept();
                lastTick = now;
                if (const std::unique_ptr<RunDone> lost = run.take_undelivered())
                    handle_done(*lost); // may close the window
                else
                    refresh();
            }
            return 0;
        case WM_NOTIFY: {
            const NMHDR* n = reinterpret_cast<const NMHDR*>(lp);
            if (n->idFrom == ID_TAB && n->code == TCN_SELCHANGE)
                show_page(TabCtrl_GetCurSel(tab));
            return 0;
        }
        case WM_COMMAND:
            if (LOWORD(wp) == IDCANCEL) { // Esc (IsDialogMessage): the same as closing the window
                SendMessageW(h, WM_CLOSE, 0, 0);
                return 0;
            }
            if (HIWORD(wp) == EN_CHANGE && !setting) {
                if (LOWORD(wp) == ID_MB) {
                    mbAuto = read_text(hMB).empty();
                    if (mbAuto)
                        apply_auto_mb();
                } // typed a value = manual; cleared = automatic
                else if (LOWORD(wp) == ID_THR && mbAuto)
                    apply_auto_mb(); // thread count changed: refill memory automatically
            }
            if (HIWORD(wp) == EN_CHANGE &&
                (LOWORD(wp) == ID_MB || LOWORD(wp) == ID_THR || LOWORD(wp) == ID_LOOPS || LOWORD(wp) == ID_MINUTES ||
                 LOWORD(wp) == ID_COVER ||
                 LOWORD(wp) ==
                     ID_MAXLOG)) { // also for a change the program made: the lines under the fields follow the text
                update_inputs();
                if (built)
                    apply_view();
            }
            if (LOWORD(wp) == ID_START && HIWORD(wp) == BN_CLICKED) {
                if (run.busy())
                    apply_gate(gate.on_stop_click(plat::now()));
                else
                    start_run();
            }
            if (LOWORD(wp) == ID_COPY && HIWORD(wp) == BN_CLICKED)
                copy_result();
            if (LOWORD(wp) == ID_OPENLOG && HIWORD(wp) == BN_CLICKED)
                open_log_file();
            if (LOWORD(wp) == ID_OPENLOGDIR && HIWORD(wp) == BN_CLICKED)
                open_log_folder();
            if (LOWORD(wp) == ID_LPHELP && HIWORD(wp) == BN_CLICKED)
                MessageBoxW(h, large_pages_help(largePageSupport).c_str(), kAppTitle, MB_OK | MB_ICONINFORMATION);
            return 0;
        case kRunDone: {
            const std::unique_ptr<RunDone> done(reinterpret_cast<RunDone*>(lp));
            if (done)
                handle_done(*done);
            return 0;
        }
        case WM_CTLCOLORSTATIC: {
            // System colours for everything; the error count turns red while it is above zero (not in high contrast)
            HDC dc = reinterpret_cast<HDC>(wp);
            // the read-only Output box comes here too; a scrolling edit has to paint its own background
            SetBkMode(dc, reinterpret_cast<HWND>(lp) == hOutput ? OPAQUE : TRANSPARENT);
            SetBkColor(dc, GetSysColor(COLOR_WINDOW));
            const bool red = lastErr > 0 && !highContrast && reinterpret_cast<HWND>(lp) == hErr;
            SetTextColor(dc, red ? kErrorRed : GetSysColor(COLOR_WINDOWTEXT));
            return reinterpret_cast<LRESULT>(GetSysColorBrush(COLOR_WINDOW));
        }
        case WM_SYSCOLORCHANGE:
        case WM_SETTINGCHANGE:
            on_setting_change();
            return DefWindowProcW(h, msg, wp, lp);
        case WM_POWERBROADCAST:
            if (wp == PBT_APMSUSPEND)
                mark_slept();
            return TRUE;
        case WM_CLOSE:
            apply_gate(gate.on_close(plat::now()));
            if (gate.running()) {
                // the Force quit button is on the Testing page: show it when it is offered
                if (gate.force_offered() && TabCtrl_GetCurSel(tab) != 0) {
                    TabCtrl_SetCurSel(tab, 0);
                    show_page(0);
                }
                apply_view();
            }
            return 0;
        case WM_ENDSESSION: // WM_QUERYENDSESSION is left to DefWindowProc, which agrees: a cancelled shutdown stops
                            // nothing
            if (wp)
                on_session_end();
            return 0;
        case WM_DESTROY:
            KillTimer(h, kTimerId);
            release_shutdown_block();
            run.close_log();
            for (MSG m{}; PeekMessageW(&m, h, kRunDone, kRunDone, PM_REMOVE);) // a result nobody will read any more
                delete reinterpret_cast<RunDone*>(m.lParam);
            PostQuitMessage(exitCode);
            return 0;
        }
        return DefWindowProcW(h, msg, wp, lp);
    }
};

namespace {

LRESULT CALLBACK wnd_proc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_NCCREATE) { // the object comes in through CreateWindowExW's last argument
        const CREATESTRUCTW* cs = reinterpret_cast<const CREATESTRUCTW*>(lp);
        MainWindow::Impl* created = static_cast<MainWindow::Impl*>(cs->lpCreateParams);
        created->wnd = h;
        SetWindowLongPtrW(h, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(created));
        return DefWindowProcW(h, msg, wp, lp);
    }
    MainWindow::Impl* self = reinterpret_cast<MainWindow::Impl*>(GetWindowLongPtrW(h, GWLP_USERDATA));
    if (!self)
        return DefWindowProcW(h, msg, wp, lp);
    const LRESULT result = self->handle(h, msg, wp, lp);
    if (msg == WM_NCDESTROY)
        SetWindowLongPtrW(h, GWLP_USERDATA, 0);
    return result;
}

} // namespace

MainWindow::MainWindow() = default;
MainWindow::~MainWindow() = default;

std::unique_ptr<MainWindow> MainWindow::create(HINSTANCE inst, int show, bool selftest) {
    // Only the classes this window uses: tab, up-down, and the standard ones (button, edit, static, combo box).
    INITCOMMONCONTROLSEX icc{sizeof icc, ICC_TAB_CLASSES | ICC_UPDOWN_CLASS | ICC_STANDARD_CLASSES};
    if (!InitCommonControlsEx(&icc)) {
        MessageBoxW(nullptr, kWindowFailed, kAppTitle, MB_OK | MB_ICONERROR);
        return nullptr;
    }

    std::unique_ptr<MainWindow> mw(new MainWindow());
    mw->impl_ = std::make_unique<Impl>();
    Impl& w = *mw->impl_;
    w.selftest = selftest;
    w.inst = inst; // w.dpi is set from the window itself in WM_CREATE (build_ui)

    WNDCLASSEXW wc{};
    wc.cbSize = sizeof wc;
    wc.lpfnWndProc = wnd_proc;
    wc.hInstance = inst;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hbrBackground = reinterpret_cast<HBRUSH>(static_cast<INT_PTR>(COLOR_WINDOW + 1));
    wc.lpszClassName = kWindowClass;
    wc.hIcon = LoadIconW(nullptr, IDI_APPLICATION);
    wc.hIconSm = wc.hIcon;
    if (!RegisterClassExW(&wc)) {
        MessageBoxW(nullptr, kWindowFailed, kAppTitle, MB_OK | MB_ICONERROR);
        return nullptr;
    }

    // The size here is only a start: WM_CREATE fits the window to the layout (fit_window) before it is shown.
    const DWORD style = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX; // no WS_CLIPCHILDREN: the window
    // paints inside the group boxes, which paint only their frame
    const DWORD ex = WS_EX_CONTROLPARENT;
    HWND hw = CreateWindowExW(ex, kWindowClass, kAppTitle, style, 0, 0, 300, 300, nullptr, nullptr, inst, &w);
    if (!hw) {
        MessageBoxW(nullptr, kWindowFailed, kAppTitle, MB_OK | MB_ICONERROR);
        return nullptr;
    }
    apply_caption_style(hw, w.highContrast);
    ShowWindow(hw, selftest ? SW_HIDE : show);
    UpdateWindow(hw);
    return mw;
}

bool MainWindow::translate_dialog(MSG* msg) {
    // A multi-line edit asks for every key, Tab included, and hands it to a dialog box this window is not.
    if (msg->message == WM_KEYDOWN && msg->wParam == VK_TAB && msg->hwnd == impl_->hOutput) {
        const BOOL back = GetKeyState(VK_SHIFT) < 0;
        SetFocus(GetNextDlgTabItem(impl_->wnd, msg->hwnd, back));
        return true;
    }
    return IsDialogMessageW(impl_->wnd, msg) != FALSE;
}

} // namespace ddr5::gui
