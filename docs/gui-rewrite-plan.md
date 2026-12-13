# Plan: rewrite the Windows GUI (plain Win32)

Status: points 1, 2, 4-11, 13 done; 3, 12 and 14 need checks on a real machine; 15 lacks an icon and a screenshot. Same format as `fix-list.md`: each point has a "done when" line.
GUI sources are in `src/gui/`.

Why: `src/main_gui.cpp` (~700 lines) mixed layout, run control, logging and state in one global `App`, with the open
problems of `fix-list.md` §11 (shows "Finished" after an internal error; no tested size or lock state; silent clamping,
`_wtoi` parsing; wrong text widening; system-DPI only; weak logoff and second-Ctrl-C handling). Never compiled or run
by the reviewer.

Constraints:
- Plain Win32: `<windows.h>`, Common Controls 6. No Qt, wxWidgets, ImGui, WinUI, .NET; no new dependency.
- Windows 10/11 x64 (the tests need AVX2 anyway).
- Engine (`ddr5engine`, `Settings`, `run_suite`, `Run`) unchanged; the GUI is a front-end.
- MSVC (`cl.exe`).
- No Windows toolchain where this was written: every point is first checked by the Windows CI job; the GUI needs a
  manual run on a real machine before it counts as done.

## Rules for the whole rewrite

- [ ] Unicode: `W` APIs only, `UNICODE`/`_UNICODE` defined, no `A` calls. Engine text (UTF-8/ASCII `std::string`) goes
      through `MultiByteToWideChar(CP_UTF8,...)`, never `std::wstring(s.begin(), s.end())`.
- [ ] Check every API result that can fail (`CreateWindowExW`, `RegisterClassExW`, `CreateFontIndirectW`, `SetTimer`,
      file open); show a clear message, no half-built window.
- [ ] No raw globals for logic: one `App` owned by the window (`SetWindowLongPtr(GWLP_USERDATA)`); pure logic in small
      testable units outside the Win32 code.
- [ ] RAII for handles (`HFONT`, `HANDLE`, `HMODULE`, `FILE*`).
- [ ] Only the UI thread touches controls; the worker only posts messages.
- [ ] No blocking on the UI thread: no `join()`/wait in a handler reachable during a run (`StopGate` exists for this).
- [ ] Warnings stay on: `/W4 /w44365 /WX` in CI, no `#pragma warning(disable)`.
- [ ] All strings in one table in one file (consistent wording, later translation).

## 1. Split the code into files [prerequisite]

**Problem.** Layout, run control, log file and state in one file and one global.

**Fix.**
- [x] `gui_main.cpp`: `wWinMain`, single-instance check, AVX2 check, message loop only.
- [x] `gui_window.cpp/.h`: window class, `WndProc`, control creation, layout.
- [x] `gui_run.cpp/.h`: starts/stops the engine; owns `Run`, the worker thread, the log writer.
- [x] `gui_model.h`: plain data (form values, result text), no Win32 types, unit-testable. `UiState` comes with the
      state machine of point 7.
- [x] `gui_text.cpp/.h`: UTF-8 to UTF-16 helpers and all user-visible strings.
- [x] `gui_dpi.cpp/.h`: DPI helpers (point 4).
- [x] CMake: GUI target lists these files; `app.rc`, `app.manifest` stay. `gui_run.cpp` is built as the
      `ddr5gui_logic` library on every platform, so the Linux (Clang) CI job compiles it.
- [x] `gui_win.h` (not in the first list): the only header including `<windows.h>` (Unicode, `NOMINMAX`, lean).

**Done when.** `main_gui.cpp` is gone, the GUI builds, no file mixes Win32 calls with run logic.

**Status: done.** Verified by GitHub Actions only (Clang on Linux; MSVC `/W4 /w44365 /WX` on Windows): format, Linux
build and unit tests, selftest (none, ASan+UBSan, TSan), Windows build all pass. Not run on a real machine (point 14).
Behaviour unchanged except: no `A` calls (`MessageBoxA` removed); engine text via `MultiByteToWideChar`; failure to
register the class, create the window or set the timer is reported; fonts are deleted; planned memory and thread values
are written back to the fields together (one `setting` guard).

## 2. Entry point, manifest, single instance

**Fix.**
- [x] `wWinMain` (UTF-16 command line).
- [x] Manifest: `<dpiAwareness>PerMonitorV2</dpiAwareness>` plus `<dpiAware>true/pm</dpiAware>` fallback,
      `<longPathAware>`, UTF-8 `activeCodePage`, Common Controls 6, `supportedOS` Windows 10/11 only, `asInvoker`.
- [x] AVX2 check first, before anything else.
- [x] Single-instance mutex (`Global\...`); bring the first window forward via registered window message or `FindWindow`
      retry; handle `ERROR_ACCESS_DENIED` the same way.
- [x] `InitCommonControlsEx` with only the classes used.
- [x] Real exit code: 0 normal, 1 window creation failed, 2 unsupported CPU.

**Done when.** The exe starts only on Windows 10+; a second start activates the first.

**Status: done.** Actions only (all jobs pass, incl. Windows `/W4 /w44365 /WX`). Not started on a real machine (point 14),
so "Windows 10+ only" and "second start activates the first" are unconfirmed there. Already in place from point 1 and
kept: `wWinMain`, AVX2 check first, `Global\` mutex with the `ERROR_ACCESS_DENIED` case and `FindWindow` retry. Changes:
- Mutex handle closed by a guard (was leaked).
- Manifest: added `PerMonitorV2` + `true/pm` fallback, `longPathAware`, UTF-8 `activeCodePage`. `supportedOS` was already
  the Windows 10/11 id only; Common Controls 6 and `asInvoker` unchanged.
- `InitCommonControlsEx` already listed only the used classes (tab, up-down, standard); its result is now checked and a
  failure reported like a window failure.
- Exit codes are named constants (0, 1, 2); a `GetMessageW` error returns 1 (was an uninitialised value).
- Interim effect, gone with point 4: window was per-monitor DPI aware but laid out at the primary monitor's DPI, so
  dragging to a monitor with another scaling showed the wrong size.

## 3. Window, layout, controls

**Fix.**
- [x] Controls from a layout table (id, type, text, row, column, span), not hand-written pixels; one function computes
      rectangles from client size, DPI and font metrics.
- [x] `SetWindowPos` with `DeferWindowPos` to move many controls at once (no flicker); handle `WM_SIZE` even though the
      window is fixed-size, so resizable is a small change later.
- [x] Message font from `SystemParametersInfoForDpi(SPI_GETNONCLIENTMETRICS)` (usually Segoe UI 9 pt), not a hard-coded
      face; one larger font derived from it for the Start button.
- [x] Z-order and tab order from creation order plus `WS_TABSTOP`/`WS_GROUP`, verified, not patched later (old code
      needed `fix_z_order`).
- [x] Keyboard: `IsDialogMessageW` for Tab/Shift-Tab/arrows; mnemonics (`&Start`); Enter starts; Esc = close rule;
      default button `BS_DEFPUSHBUTTON`.
- [x] Group boxes only where they group; labels `STATIC` with `SS_NOPREFIX` where text may contain `&`.
- [x] Frequently updated text (time, pages, errors) goes through a set-only-if-changed helper.
- [x] No hand painting. Colours from `GetSysColor`/`WM_CTLCOLOR*`; the red error count is the only custom colour; none
      in high-contrast mode.
- [x] Dark mode out of scope for v1 (Win32 controls do not support it cleanly).

**Done when.** Correct at 100/150/200 % scaling; every control reachable by keyboard; tab order follows visual order.

**Status: code done (9aee406); "done when" not checked.** Scaling at 100/150/200 % and keyboard-only use need a real
machine (`gui-test.md`).

## 4. DPI (per-monitor v2)

**Fix.**
- [x] Manifest value from point 2; `GetDpiForWindow` at run time, not `GetDeviceCaps` once at start.
- [x] `WM_DPICHANGED`: resize to the suggested rectangle, recreate fonts, re-run layout.
- [x] All sizes from one `Scale(px)` helper using the current window DPI.
- [x] `AdjustWindowRectExForDpi` for the frame.
- [x] Dialogs and message boxes owned by the window (same monitor).

**Done when.** Dragging between a 100 % and a 150 % monitor stays sharp and correctly laid out.

**Status: done.** Actions only (format, Linux build and unit tests, selftest none/ASan+UBSan/TSan, Windows build with
`/W4 /w44365 /WX` incl. GUI link): all pass. Not run on a real machine; the "done when" line needs two monitors and stays
on the point-14 manual checklist. Changes:
- `gui_dpi.h/.cpp`: `system_dpi()` (`GetDeviceCaps`, read once) removed. `window_dpi(HWND)` calls `GetDpiForWindow` each
  time; `scale_px` and `valid_dpi` are plain C++ in the header, unit-tested (`tests/gui_dpi_tests.cpp`).
- `build_ui` reads DPI from the window, so the first layout fits the starting monitor.
- `WM_DPICHANGED` (`on_dpi_changed`): new DPI; new fonts for every control (`apply_fonts`; old fonts deleted only after no
  control uses them); font units and tab strip re-measured; window resized to the layout at the new DPI, top-left at the
  corner Windows suggests; layout re-run. Size comes from the layout, not the suggested rectangle, so the client area
  stays exact when the font rounds differently.
- `fit_window`: `AdjustWindowRectExForDpi` for the frame; first placement centred in the work area of the window's
  monitor, not the primary screen.
- Message boxes after window creation already used the window as owner; the ownerless ones are shown before it exists
  (startup failures, second instance) and cannot have one.
- Point-2 interim effect (wrong size on a monitor with another scaling) is gone.
- Not done here (point 13): `WM_SETTINGCHANGE` for a changed text size does not re-create fonts.

## 5. Input fields and validation

**Problem.** Input was clamped silently and parsed with `_wtoi`/`_wtoi64`.

**Fix.**
- [x] Parse with `wcstoull`/`std::from_chars` into a checked result: *empty*, *ok(value)*, *not a number*, *out of
      range*. No silent clamping.
- [x] Bad input: short message next to the field (inline label or `EM_SHOWBALLOONTIP`), user's text kept, Start
      disabled until valid, valid range stated.
- [x] Megabytes: empty = automatic; the field shows the planned value and the source of the limit ("90 % of free RAM").
      Manual range 64 MB up to what `sizing::plan` allows.
- [x] Threads: 1 up to the logical CPUs the process may use (`plat::ncpu()`); larger is an error, not a silent change.
- [x] `ES_NUMBER` as typing help only, not validation (pasted text still gets in).
- [x] Keep up/down controls (`UPDOWN_CLASSW`), 32-bit ranges, acceleration.
- [x] Validation rules are a plain function in `gui_model.h`, unit-tested in `tests/gui_model_tests.cpp`.

**Done when.** `abc`, `0`, `-5`, a huge number and a pasted `12 34` each give a clear message and never start a run.

**Status: done.** Actions only (format, clang-tidy report, Linux build and unit tests, selftest none/ASan+UBSan/TSan,
Windows `/W4 /w44365 /WX` incl. GUI link): all passed on commit 794c391. Not run on a real machine: proven for the rules
(`gui_model.gui_input`), not yet by typing into the window (point 14). Changes:
- `gui_model.h`: `parse_number` takes digits only (no sign, separator or other-script digits; end blanks ignored) and
  returns Empty, Ok, NotANumber or TooBig. `check_threads`, `check_megabytes` return Automatic, Valid, NotANumber,
  TooSmall or TooLarge with the range. `validate_form` checks the whole form; `settings_from_form` builds the engine
  `Settings`. Old clamps `threads_for_auto`, `threads_from_form`, `megabytes_from_form` removed.
- Window: field text read whole (old 31-char buffer cut long pastes silently; `_wtoi64` read `12 34` as 12). Two status
  lines under the fields (inline labels) give the problem and valid range, or for an automatic size its source (90 % of
  free memory, free memory minus 512 MB, page file, 64 MB floor). User text never changed. Start disabled while a field
  is invalid; re-checked in `start_run`. Nothing checked during a run (fields locked; free memory is the run's own doing).
- Ranges: Threads 1..usable CPUs (before: 0 or non-number = every CPU; above 256 cut to 256). Megabytes 64..what
  `sizing::plan` allows for current free memory and commit limit, never above machine RAM (before: up to total RAM, then
  cut by the engine). Up-down ranges follow these, set once at window build (changing later could make the control
  rewrite the typed text).
- Unchanged: empty Threads = every usable CPU; empty/cleared Megabytes refilled with the automatic size; `ES_NUMBER`
  stays a typing help.
- Layout: two new rows on the Testing page (window is taller).
- Free memory changes while the window is open, so a once-valid size can become too large (line says so, Start
  disabled) until lowered.

## 6. Settings sent to the engine

**Fix.**
- [x] `Settings` built from validated form values in one function (`gui_model.h`), no Win32 calls, unit-tested.
- [x] Missing engine options added: **Allow running with unlocked memory** (default off, with warning text; the GUI
      used to force it on), **maximum errors logged** (`maxLog`), **loops/time limit**, **coverage target**.
- [x] Advanced settings on a second tab, defaults unchanged. Limits (loops, minutes, coverage target, errors written) on
      a third tab, "Limits".
- Decision: the GUI saves no settings (no file, no registry key); every start shows the defaults. The log (point 10) is
  separate.

**Done when.** Every engine option that makes sense in a GUI is shown or listed as CLI-only. CLI-only: `-f`, `--seed`,
`--flush`, `--test-seconds`, `--log FILE` (GUI has its own log, point 10), `--no-large-pages` (GUI always asks; point 7
shows the outcome), `--list`, `--version`.

**Status: done.** Actions only (format, clang-tidy report, Linux build and unit tests, selftest none/ASan+UBSan/TSan,
Windows `/W4 /w44365 /WX` incl. GUI link): all passed on commit 41d9c9b. Not run on a real machine. Changes:
- `settings_from_form` (point 5) now passes the new options.
- Advanced tab: **Allow unlocked memory**, off by default, with warning text. A run refused for unlockable memory now says
  so in GUI words and names this box (the engine's last line names `--allow-unlocked`). With the new default, a machine
  where locking fails needs the box ticked.
- Third tab **Limits**: Loops, Minutes, Coverage % (run stops by itself, counts as finished; empty or 0 = until
  stopped), Errors written (`maxLog`; empty = 200, 0 = all). Maxima: 1,000,000 loops, 10,000,000 minutes, 100 %,
  1,000,000 errors. Checked like the point-5 fields; the line under them names the first wrong field, and since Start is
  on the Testing page the tab caption becomes "Limits (!)". A third tab instead of more Advanced rows keeps the window
  short enough for small screens.
- CLI-only options: see "Done when".
- No settings saved; defaults at every start.
- New layout kind `Caution` (wrapped text, up to three lines) for the warning and the Limits line.

## 7. Running a test: result, status, state machine

**Problem.** After an internal error the status says "Finished"; tested size and lock state never shown.

**Fix.**
- [x] State machine in `gui_model.h`: `Idle -> Starting -> Running -> Stopping -> Done(result)`; every button, field and
      text derived from the state in one function.
- [x] Result from the `run_suite` exit code, shown exactly: 0 finished, 1 errors found, 2 could not start, 3 internal
      error, 4 stopped. "Finished" only for 0. A user stop is "Stopped", never "Finished".
- [x] Engine result struct (exit code, tested bytes, memory locked y/n, large pages y/n, last message) returned next to
      the exit code; the CLI can use it too. (Prerequisite change in `suite.cpp`/`suite.h`.)
- [x] "Test status" box shows: tested memory (MB actually allocated, may be below requested), locked/not locked, large
      pages, current test name, time, pages verified, error count.
- [x] Engine error text in a read-only multi-line edit control (selectable, copyable), not only a message box; message
      box only for "could not start".
- [x] Copy-to-clipboard button for the full result text.
- [x] Exception in the worker is caught, becomes "Internal error" with the message, never ends the process silently.
- [x] Start button toggles Start / Stop / Force quit, driven only by the state machine and the existing `StopGate`.

**Done when.** Exit codes 0-4 and a thrown exception each show their own correct text; tested size and lock state always
visible.

**Status: done.** Linux `tools/check.sh` passes. The window was also cross-built with mingw-w64 and run under Wine
(start, stop, close during a run, Output tab, Tab key); not yet built with MSVC or run on a real machine. Changes:
- `gui_model.h`: `UiState`, `RunOutcome`, `outcome_of`, `ui_view` decide Start/Stop/Force quit, the locked fields and
  the status line; unit-tested (`gui_model.run_state`). A stop asked for by the user that cuts the allocation short
  (engine exit 2) shows "Stopped", with no message box.
- No separate engine result struct: `Run::Status` gained `locked` and `largePages`, which with `regionBytes` stay
  readable after the run; the exit code and the last message were already with the front-end.
- "Test status" box: tested memory, memory locked, large pages ("-" until the memory is allocated).
- Fourth tab **Output**: read-only text of the run (newest 64 KB; the log file has all of it) and **Copy to clipboard**.
- Fixed: the timer put "Finished" back over "Could not run"; group boxes had unpainted (black under Wine) interiors
  because of `WS_CLIPCHILDREN`. The window is wider (176 dialog units) so that four tabs fit.

## 8. Worker thread and messages

**Fix.**
- [x] One worker `std::thread` started inside a `try` as the engine's `try_start` helper allows (failed start reported,
      not fatal); always joined before `Run` is destroyed.
- [x] Worker ends with `PostMessageW(WM_APP_RUN_DONE)` carrying a pointer to a heap result struct (not a bare `int`);
      UI thread takes ownership; no leak if the post fails.
- [x] Progress polled every 500 ms by `WM_TIMER` from `Run::status()` (thread-safe); timer may stop while minimised; the
      GUI must not slow the test.
- [x] GUI thread holds the log mutex only to copy the last line.
- [x] Worker never touches a control.

**Done when.** 100 consecutive start/stop cycles in a debug build show no leak and no deadlock.

**Status: done.** `gui_run.start_stop_cycles` (100 cycles by default; `DDR5_GUI_CYCLES=n` changes it; each costs 250 ms of
the engine's monitor loop) is clean under ASan+UBSan with leak detection and under TSan on Linux. Eight start/stop cycles in
the window under Wine. No Windows debug-CRT leak check yet (point 14). Changes:
- The worker posts a `RunDone` (exit code, last engine line) that the UI thread owns. It is allocated before the thread
  starts. If the post fails the result is kept and `WM_TIMER` picks it up; a result still queued at `WM_DESTROY` is freed.
- Two locks in `GuiRun`: the UI takes only the one for the text in memory, never the one held during file writes.
- `GuiRun`'s destructor asks a run that is still going to stop before joining it.
- The timer reads `Run::status()` once per tick. It keeps running while minimised (the error beep needs it).
- Already in place: one worker started through `try_start`, joined before `Run` is destroyed, no control access.

## 9. Stop, close, logoff, Ctrl-C

**Fix.**
- [x] Keep `StopGate` (unit-tested); the GUI reports events to it and executes its answer.
- [x] `WM_CLOSE` while running: request stop, show "Stopping, then closing...", close when the run is done; after the
      delay offer Force quit, as today.
- [x] `WM_QUERYENDSESSION`/`WM_ENDSESSION` (logoff, shutdown): request stop, flush and close the log, let Windows
      continue; block shutdown only a few seconds; `ShutdownBlockReasonCreate` only while a run is active, released
      afterwards.
- [x] A second request while stopping (second click, second close) never starts a second stop; it only moves the gate to
      the Force-quit offer.
- [x] `TerminateProcess` only from the explicit Force quit.
- [x] Console Ctrl-C does not apply to a `WIN32` program; no handler (drop it from the old notes).

**Done when.** Closing the window, pressing Stop twice, logoff and Task Manager kill during a run each leave a complete
log and no orphan process.

**Status: done.** Linux `tools/check.sh` passes; logoff tried under Wine (`wineboot --end-session` during a run: summary
in the log, process gone). Not tried on a real machine. Changes:
- `WM_ENDSESSION`: notes it in the log, requests the stop, waits up to 4 s for `run_suite` to return
  (`GuiRun::wait_ended`), closes the log. These are the only places the UI thread waits: `wait_ended`, and the log note
  just before it (`GuiRun::note` takes the file lock, so it waits if the engine is writing). `WM_QUERYENDSESSION` is left to
  `DefWindowProc`, so a shutdown that is cancelled does not stop the test.
- `ShutdownBlockReasonCreate` while a run is active, destroyed when it ends.
- `StopGate`: closing again while stopping now offers Force quit at once and never ends the process (before: a second
  close after 3 s did). Only the Force quit button calls `TerminateProcess`.
- Already in place: close during a run, no console Ctrl-C handler, log flushed on every write.

## 10. Log file

**Fix.**
- [x] Path `%LOCALAPPDATA%\ddr5ramtest\ddr5ramtest.log`, not next to the exe (may be read-only). Create the folder; fall
      back to `%TEMP%`; show the path used in the window.
- [x] Open UTF-8, append; header line with version, settings, date.
- [x] Check every write; first failure sets a log-failed flag shown in the result text (as today).
- [x] Flush per error block (crash loses nothing), not per progress line.
- [x] **Open log** and **Open log folder** buttons (`ShellExecuteW`, result checked).
- [x] Log writer is a class with its own mutex and a unit test (open failure, write failure, fallback path).

**Done when.** Full disk, read-only folder and locked file each give a visible message and the run still works.

**Status: done.** Linux `tools/check.sh` passes; the new and the run-control tests also pass under ASan+UBSan and TSan. The
Windows files were only syntax-checked here (mingw-w64, `-Wall -Wextra -Wconversion -Wsign-conversion -Wshadow`, clean);
MSVC `/W4 /w44365 /WX` is the CI Windows job, and nothing was run on a real machine (point 14). Changes:
- `gui_log.h/.cpp`: `LogWriter` (plain C++, own mutex) opens the file for appending, makes the folder, tries the fallback
  when the usual path cannot be opened, and flushes once per `write()`. The engine's text reaches it as whole blocks (one
  error report, one message) and progress lines are only printed for the console front-end (`log.console`), so that is a
  flush per block. A failed write sets
  `failed()` until the next `open()`; later blocks are tried again. `make_log_paths` builds the two paths. Tests in
  `tests/gui_log_tests.cpp`: the paths, folder creation and appending, fallback and no log, a full disk (`/dev/full`, POSIX
  only), and four threads writing whole blocks.
- `GuiRun` uses it (its own file, file lock and flags are gone); `LogPlace::Exe` is now `LogPlace::Normal`.
- Window: the log is `%LOCALAPPDATA%\ddr5ramtest\ddr5ramtest.log` (fallback `%TEMP%\ddr5ramtest.log`; before, next to the
  exe). The Output tab names the file in use (before the first run, the one that will be used; the fallback is marked) and
  has **Open log** and **Open log folder**. `ShellExecuteExW` with the result checked; a `.log` with no program opens in
  Notepad; a file or folder that does not exist yet, or a failure, gets a message box. The log box is shorter (168 instead
  of 232 dialog units) so the window is not taller; `gui_layout.gui_layout` checks that the Output page is no taller than
  the Testing page. `shell32` is linked in CMake.
- What the user sees for each case of "done when": no usable log, the Output tab says so; the usual folder not usable, it
  names the fallback; a write that fails, a run that finds errors says "log file incomplete (disk full?)". A run that finds
  no errors and loses a write says nothing (only its header and a few messages are written). A log locked by another
  program is the "cannot be opened" case on Windows, so it takes the fallback; that has not been tried there.

## 11. Memory, privileges, large pages

**Fix.**
- [x] Show whether the process has "Lock pages in memory" (`SeLockMemoryPrivilege`) and how to get it (link-style label
      opening a short help text). The engine already requests the privilege; the GUI only reports it.
- [x] No elevation request; manifest stays `asInvoker`; text explains large pages.
- [x] Warn before starting when the planned size exceeds free RAM (`sizing::plan`), with the number.
- [x] Free/total memory shown via 500 ms timer, set-only-if-changed.

**Done when.** A user without the privilege sees "large pages: no" and the reason before and after the run.

**Status: done.** Linux `tools/check.sh` passes; the window was cross-built with mingw-w64 and tried under Wine (status
line, help box, a 256 MB run). Not run on a real machine. Changes:
- The window reads the process token once: "Large pages" shows "no: no privilege" or "no: not supported" before and
  after a run; with the privilege, a run that got none shows "no: none obtained".
- Advanced tab, Memory box: **Large pages help...** opens the reason and the steps to get the privilege. No elevation is
  requested.
- Free RAM: a typed size above what a run would be given was already refused with the most allowed (point 5), and the
  automatic size is recomputed at Start; no second warning was added. The 500 ms memory display was already there.
- Shortened the last line of the Advanced help text, which was cut off under Wine.

## 12. Accessibility and usability

**Fix.**
- [ ] Accessible name for every control (static label before edit, no `WM_GETOBJECT`); check with Narrator and
      Accessibility Insights.
- [x] Text contrast follows system colours; the red error count is never the only signal (also text "errors found").
- [x] Tooltips (`TOOLTIPS_CLASS`) per field with unit and allowed range.
- [x] No fixed minimum font size; layout survives larger Windows text size.
- [x] Beep on error stays optional (`MessageBeep`); `FlashWindowEx` on the taskbar button when an error is found while
      the window is inactive.
- [x] No tray/notification in v1.

**Done when.** The whole window is usable with keyboard only and with Narrator; texts read in a sensible order.

**Status: code done, not checked with a screen reader.** Linux `tools/check.sh` passes; cross-built with mingw-w64 and
tried under Wine. The first box and the "done when" line need Narrator on a real machine (point 14). Changes:
- The Output box has a label ("Run text:", Alt+X).
- Error count reads "N - errors found" above zero; the taskbar button flashes when errors appear in an inactive window.
- Tooltips on the six number fields: what the field is and the allowed range.
- Already in place: system colours, font sizes from the system font, optional beep, no tray icon.

## 13. Robustness against the system

**Fix.**
- [x] No DLL loads by name from the current directory: `LoadLibraryExW(..., LOAD_LIBRARY_SEARCH_SYSTEM32)` (already so
      for `dwmapi`; keep) and `SetDefaultDllDirectories` early.
- [x] `DwmSetWindowAttribute` through the import library where available, not a hand-made function pointer, unless a
      Windows 10 build needs the dynamic path (check the minimum build).
- [x] Caption colour (maroon) is optional polish: failure ignored; skip in high-contrast mode; decide whether to keep.
- [x] `WM_SETTINGCHANGE` (theme, text size): re-create fonts, re-run layout.
- [x] `WM_POWERBROADCAST`/sleep: note in the result that the run was interrupted by sleep if the clock jumped.

**Done when.** None of these calls can fail program start.

**Status: done.** Linux `tools/check.sh` passes; the window was cross-built with mingw-w64 and started under Wine.
Theme, text-size and sleep handling have not been tried on a real machine. Changes:
- `SetDefaultDllDirectories(LOAD_LIBRARY_SEARCH_DEFAULT_DIRS)` first in `wWinMain`.
- `dwmapi` stays loaded by hand from System32: an import would be resolved before that call, from the program's folder
  first. Caption colour kept; system colours in high-contrast mode, also when it is switched while running.
- `WM_SETTINGCHANGE` re-creates fonts and layout when the message font changed.
- Sleep: `PBT_APMSUSPEND`, or a gap of a minute between two timer ticks, adds a line to the log and output and
  "(interrupted by sleep)" to the final status.

## 14. Tests

- [x] Pure-logic unit tests in `tests/` (also run on Linux): input validation, form to `Settings`, state machine and
      per-state display, UTF-8/UTF-16 conversion (non-ASCII, invalid sequence, empty), log writer failures. These files
      contain no Win32 headers and compile everywhere.
- [x] Windows CI job builds the GUI and runs the unit tests with `/WX`.
- [x] Smoke test on the Windows runner: GUI started with a hidden `--selftest` switch creates the window, runs a 5 s
      quick suite on 64 MB, checks the result text via `GetWindowTextW`, exits with a code. Also proves the tab-control
      z-order problem is gone.
- [x] Manual checklist (`docs/gui-test.md`): 100/150/200 % scaling, two monitors with different scaling, keyboard only,
      Narrator, high contrast, Stop, close during a run, logoff during a run, read-only exe folder, full disk, no
      privilege, a run with injected errors.
- [ ] Sanitizers do not run for the Windows GUI; use Application Verifier and a debug-CRT leak check in the manual run.

**Done when.** CI runs the smoke test on every push; the manual checklist has been done once on a real machine.

**Status: automated part done; the manual checklist has not been run.** Changes:
- `ddr5ramtest.exe --selftest` (hidden window, quick set on 64 MB, stopped after 5 s) checks the Tab order, the status,
  tested size, error count and run text; exit 0 or 3, report in `%TEMP%\ddr5ramtest-selftest.txt`. The Windows CI job
  runs it on every push. No message box is shown in this mode.
- `tests/gui_text_tests.cpp` (Windows only, since the conversions call Win32); the other pure-logic tests already existed.
- `docs/gui-test.md` is the manual checklist.

## 15. Build, packaging, docs

**Fix.**
- [x] CMake target `ddr5ramtest` (WIN32, MSVC) lists the new files; libraries named in CMake only, not also via
      `#pragma comment(lib)`.
- [ ] `app.rc`: version resource as today, plus a real `.ico` instead of `IDI_APPLICATION`.
- [x] README GUI section (fields, log location, getting large pages, result texts) and a CI screenshot.
- [x] `fix-list.md` §11 ticked off point by point with the commit that did it.
- [x] Release-notes line: log file location changed.

**Done when.** A fresh clone builds on Windows with `build.bat`; the README matches the program.

**Status: done except the icon and the screenshot.** A real `.ico` needs a design; the program still uses
`IDI_APPLICATION`. The README has no screenshot (CI takes none).

## Suggested order

1. Engine result struct (point 7 prerequisite) and pure-logic files (points 5, 6, 7 state machine, 14 unit tests):
   no Windows machine needed, testable on Linux first.
2. File split, entry point, manifest (points 1, 2).
3. Window, layout, DPI (points 3, 4).
4. Run control, stop/close/logoff, log (points 7-10).
5. Privileges, accessibility, system robustness (points 11-13).
6. Smoke test, manual checklist, docs (points 14, 15).

## Risks

- The GUI cannot be compiled where this was written; every step goes through the Windows CI job over several rounds.
  Keep commits small.
- A rewrite can lose behaviour the old code had by accident (z-order fix, delayed Force-quit offer, AVX2 check first).
  List these from the old file and check each at the end.
- Per-monitor DPI and `WM_DPICHANGED` most likely need a real two-monitor machine.

## Out of scope

- Another UI toolkit, dark mode, translations, tray icon, result charts.
- A separate worker process (`WORKER_PROCESSES.md` on branch `worker-processes-plan`). This plan keeps the engine
  in-process; the result struct of point 7 is the same prerequisite that plan needs.
