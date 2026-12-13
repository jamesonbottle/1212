#pragma once
// gui_text.h - every user-visible string of the GUI in one place, plus the UTF-8 / UTF-16 helpers.
// This header has no Win32 types, so it can be included from the pure logic (gui_model.h) on every platform; the
// conversions are implemented in gui_text.cpp.
#include <string>
#include "engine/types.h"

namespace ddr5::gui {

// ---- names that are not shown to the user ----
inline constexpr const wchar_t* kWindowClass = L"Ddr5RamTestWindow";
// Global\ so that a copy in another user session (fast user switching, RDP) counts too
inline constexpr const wchar_t* kOnceMutex = L"Global\\Ddr5RamTestSingleInstance";
inline constexpr const wchar_t* kLogFileName = L"ddr5ramtest.log";
inline constexpr const wchar_t* kLogFolderName = L"ddr5ramtest";             // under %LOCALAPPDATA%
inline constexpr const wchar_t* kSelftestSwitch = L"--selftest";             // hidden: the smoke test CI runs
inline constexpr const wchar_t* kSelftestFile = L"ddr5ramtest-selftest.txt"; // in the temp folder

// ---- window and boxes ----
inline constexpr const wchar_t* kAppTitle = L"DDR5 RAM Test";
inline constexpr const wchar_t* kAlreadyRunning =
    L"DDR5 RAM Test is already running (in another user session, or as another user).";
inline constexpr const wchar_t* kCopyFailed = L"The clipboard could not be written.";
inline constexpr const wchar_t* kWindowFailed = L"The window could not be created.";
inline constexpr const wchar_t* kCouldNotStartPrefix = L"The test could not start (";
inline constexpr const wchar_t* kCouldNotStartSuffix = L").";
inline constexpr const wchar_t* kCouldNotStartPlain = L"The test could not start.";
inline constexpr const wchar_t* kUnlockedRefused =
    L"The memory could not be locked into RAM, so the system may swap parts of it out and a clean result would prove "
    L"little. Lower Megabytes, or tick \"Allow unlocked memory\" on the Advanced tab to run anyway.";

// ---- tabs, groups and labels ----
// An & in a caption marks its Alt+letter key (a label moves focus to the field after it). Each letter is used once
// in the window: S (Start/Stop), M, R, B, E on the Testing page; C, G, T, F, U on the Advanced page; P, N, V, W on the
// Limits page; O (Copy), L (Open log), D (Open log folder) on the Output page; Q (Force quit), H (Large pages help), X
// (the run text).
inline constexpr const wchar_t* kTabTesting = L"Testing";
inline constexpr const wchar_t* kTabAdvanced = L"Advanced";
inline constexpr const wchar_t* kTabLimits = L"Limits";
inline constexpr const wchar_t* kTabLimitsError = L"Limits (!)"; // a field on that page needs fixing
inline constexpr const wchar_t* kTabOutput = L"Output";
inline constexpr const wchar_t* kLabelOutput = L"Run te&xt:";       // names the Output box for a screen reader
inline constexpr const wchar_t* kErrorsSuffix = L" - errors found"; // the red count is not the only signal
// ---- tooltips of the fields: the unit, then the allowed range (gui_model.h puts the numbers in) ----
inline constexpr const wchar_t* kTipMegabytes = L"Memory to test, in MB. Empty: automatic. ";
inline constexpr const wchar_t* kTipThreads = L"Test threads. Empty: one per usable CPU. ";
inline constexpr const wchar_t* kTipLoops = L"Stop after this many passes over the tests. Empty or 0: no limit. ";
inline constexpr const wchar_t* kTipMinutes = L"Stop after this many minutes. Empty or 0: no limit. ";
inline constexpr const wchar_t* kTipCoverage =
    L"Stop when this percentage of the memory is verified. Empty or 0: no limit. ";
inline constexpr const wchar_t* kTipMaxLog = L"Error reports written to the log. Empty: 200. 0: all. ";
inline constexpr const wchar_t* kTipAllowed = L"Allowed: ";
inline constexpr const wchar_t* kCopy = L"C&opy to clipboard";
inline constexpr const wchar_t* kOpenLog = L"Open &log";
inline constexpr const wchar_t* kOpenLogFolder = L"Open log fol&der";
// The line above those buttons: the file the log goes to (the path is put after the prefix).
inline constexpr const wchar_t* kLogFilePrefix = L"Log file:\n";
inline constexpr const wchar_t* kLogFileInTemp = L"\n(the usual folder could not be used)";
inline constexpr const wchar_t* kLogFileNone = L"No log file could be opened: the text of the run is in this tab only.";
inline constexpr const wchar_t* kNoLogToOpen = L"There is no log file to open yet. A test creates it when it starts.";
inline constexpr const wchar_t* kOpenFailed = L"Windows could not open it.";
inline constexpr const wchar_t* kGroupSystem = L"System status";
inline constexpr const wchar_t* kGroupSettings = L"Test settings";
inline constexpr const wchar_t* kGroupStatus = L"Test status";
inline constexpr const wchar_t* kGroupAdvanced = L"Advanced";
inline constexpr const wchar_t* kGroupExperimental = L"Experimental";
inline constexpr const wchar_t* kGroupMemory = L"Memory";
inline constexpr const wchar_t* kGroupLimits = L"Stop by itself";
inline constexpr const wchar_t* kLabelTotal = L"Total memory:";
inline constexpr const wchar_t* kLabelFree = L"Free memory:";
inline constexpr const wchar_t* kLabelMegabytes = L"&Megabytes:";
inline constexpr const wchar_t* kLabelThreads = L"Th&reads:";
inline constexpr const wchar_t* kLabelTested = L"Tested memory:";
inline constexpr const wchar_t* kLabelLocked = L"Memory locked:";
inline constexpr const wchar_t* kLabelLargePages = L"Large pages:";
inline constexpr const wchar_t* kNotKnown = L"-";
inline constexpr const wchar_t* kYes = L"yes";
inline constexpr const wchar_t* kNo = L"no";
// Large pages, when there are none: the value carries the reason (it has to fit the value column).
inline constexpr const wchar_t* kNoPrivilege = L"no: no privilege";
inline constexpr const wchar_t* kNoLargePageSupport = L"no: not supported";
inline constexpr const wchar_t* kNoneObtained = L"no: none obtained";
inline constexpr const wchar_t* kLargePagesButton = L"Large pages &help...";
inline constexpr const wchar_t* kHelpAvailable =
    L"This program holds the \"Lock pages in memory\" privilege, so it asks for large pages at every run.\n\n"
    L"If the status still says \"none obtained\", Windows had not enough contiguous free memory. Restart the computer "
    L"and run the test before starting other programs.\n\nThe test works without large pages.";
inline constexpr const wchar_t* kHelpNoPrivilege =
    L"Large pages need the \"Lock pages in memory\" privilege, which this program does not hold now.\n\n";
inline constexpr const wchar_t* kHelpGetPrivilege =
    L"To get it:\n"
    L"1. Run secpol.msc (Local Security Policy). Windows Home does not include it.\n"
    L"2. Open Local Policies, User Rights Assignment, Lock pages in memory.\n"
    L"3. Add your account, then sign out and in again.\n"
    L"4. With an administrator account, start this program with \"Run as administrator\".\n\n"
    L"The test works without large pages.";
inline constexpr const wchar_t* kHelpUnsupported = L"This computer offers no large pages. The test works without them.";
inline constexpr const wchar_t* kLabelDuration = L"Duration:";
inline constexpr const wchar_t* kLabelPages = L"Pages verified:";
inline constexpr const wchar_t* kLabelErrors = L"Error count:";
inline constexpr const wchar_t* kLabelCache = L"CPU &cache:";
inline constexpr const wchar_t* kLabelRng = L"RN&G:";
inline constexpr const wchar_t* kLabelSet = L"&Test set:";
inline constexpr const wchar_t* kCheckBeep = L"&Beep on error";
inline constexpr const wchar_t* kCheckStopOnError = L"Stop on &error";
inline constexpr const wchar_t* kCheckFpu = L"Stress &FPU";
inline constexpr const wchar_t* kCheckUnlocked = L"Allow &unlocked memory";
inline constexpr const wchar_t* kUnlockedWarning =
    L"Memory that can be swapped out makes a clean result prove little. Leave this off unless a run will not start.";
inline constexpr const wchar_t* kLabelLoops = L"Loo&ps:";
inline constexpr const wchar_t* kLabelMinutes = L"Mi&nutes:";
inline constexpr const wchar_t* kLabelCoverage = L"Co&verage %:";
inline constexpr const wchar_t* kLabelMaxLog = L"Errors &written:";
inline constexpr const wchar_t* kAdvancedHelp =
    L"CPU cache: Default follows each test; Bypass reads straight from DRAM (clflush every access); Cached uses "
    L"normal write-back traffic; Non-temporal uses streaming stores.\n\n"
    L"RNG: data generator for hash tests.\n\nTest set: Quick runs a shorter subset.\n\nStress FPU: an extra "
    L"AVX load.";

// Entries of the Advanced lists. The order is the order of the enums CacheMode, Rng and SuiteSet.
inline constexpr const wchar_t* kCacheItems[] = {L"Default", L"Bypass (flush)", L"Cached", L"Non-temporal"};
inline constexpr const wchar_t* kRngItems[] = {L"Default", L"SplitMix64", L"Murmur3 mix", L"Xorshift64*"};
inline constexpr const wchar_t* kSetItems[] = {L"Full", L"Quick"};

// ---- messages under the number fields (gui_model.h puts the numbers in) ----
// Each is a line under its field, so it names no field and stays short: the line is one row of the window.
inline constexpr const wchar_t* kHintWholeNumber = L"Whole number, ";
inline constexpr const wchar_t* kHintTo = L" to ";
inline constexpr const wchar_t* kHintTooSmall = L"Too small: the least is ";
inline constexpr const wchar_t* kHintTooLarge = L"Too large: the most is ";
inline constexpr const wchar_t* kHintEnd = L".";
inline constexpr const wchar_t* kHintManualMb = L" MB.";
inline constexpr const wchar_t* kHintAutoPercent = L"Automatic: 90 % of free memory.";
inline constexpr const wchar_t* kHintAutoFloor = L"Automatic: free memory minus 512 MB.";
inline constexpr const wchar_t* kHintAutoCommit = L"Automatic: limited by the page file.";
inline constexpr const wchar_t* kHintAutoMinimum = L"Automatic: the minimum, 64 MB.";
inline constexpr const wchar_t* kNameLoops = L"Loops: ";
inline constexpr const wchar_t* kNameMinutes = L"Minutes: ";
inline constexpr const wchar_t* kNameCoverage = L"Coverage: ";
inline constexpr const wchar_t* kNameMaxLog = L"Errors written: ";
inline constexpr const wchar_t* kHintLimitsOk =
    L"Empty or 0 means no limit. For Errors written, empty means 200 and 0 means all.";
inline constexpr const wchar_t* kHintAutoThreadsPre = L"Automatic: ";
inline constexpr const wchar_t* kHintAutoThreadsPost = L" (one per usable CPU).";

// ---- the Start button and the status line ----
inline constexpr const wchar_t* kStart = L"&Start";
inline constexpr const wchar_t* kStop = L"&Stop";
inline constexpr const wchar_t* kForceQuit = L"Force &quit";
inline constexpr const wchar_t* kStopping = L"Stopping...";
inline constexpr const wchar_t* kStoppingThenClosing = L"Stopping, then closing...";
inline constexpr const wchar_t* kStuck = L"Stuck? Force quit ends the program";
inline constexpr const wchar_t* kShutdownReason = L"A memory test is running.";
inline constexpr const char* kLogSessionEnd = "Windows is shutting down or signing out: stopping the run";
inline constexpr const wchar_t* kSleptSuffix = L" (interrupted by sleep)";
inline constexpr const char* kLogSlept = "The computer went to sleep during the run: the test was interrupted";
inline constexpr const wchar_t* kAllocating = L"Allocating memory...";
inline constexpr const wchar_t* kFinished = L"Finished";
inline constexpr const wchar_t* kStopped = L"Stopped";
inline constexpr const wchar_t* kCouldNotStart = L"Could not start";
inline constexpr const wchar_t* kInternalError = L"Internal error - see the Output tab";
inline constexpr const wchar_t* kInternalErrorWithErrors = L"Internal error (errors found)";
inline constexpr const wchar_t* kStoppedWithErrors = L"Stopped (errors found)";
inline constexpr const wchar_t* kErrorsSeeLog = L"Errors found - see ddr5ramtest.log";
inline constexpr const wchar_t* kErrorsLogInTemp = L"Errors found - log is in %TEMP%";
inline constexpr const wchar_t* kErrorsNoLog = L"Errors found (no log file could be written)";
inline constexpr const wchar_t* kErrorsLogIncomplete = L"Errors found - log file incomplete (disk full?)";
inline constexpr const wchar_t* kZeroDuration = L"0:00:00:00";
inline constexpr const wchar_t* kZeroPercent = L"0 %";
inline constexpr const wchar_t* kZeroPercentDecimal = L"0.0 %";
inline constexpr const wchar_t* kZero = L"0";

// ---- helpers (gui_text.cpp) ----
// Engine text (ASCII or UTF-8 in a std::string) as UTF-16. Never widen a byte at a time.
std::wstring utf8_to_wide(const std::string& s);
// Text of a std::exception (the system's ANSI code page) as UTF-16 for a message box.
std::wstring ansi_to_wide(const std::string& s);
// "d:hh:mm:ss" for a run time in seconds.
std::wstring duration_text(u64 seconds);

} // namespace ddr5::gui
