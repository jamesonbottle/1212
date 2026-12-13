#pragma once
// gui_model.h - plain data and rules of the GUI: what the form holds, how it becomes engine Settings, and what the
// window shows in each state of a run. No Win32 types and no Win32 calls, so this header compiles (and can be unit
// tested) on every platform. The window code (gui_window.cpp) reads the controls into these structs and shows what
// comes back.
#include <algorithm>
#include <charconv>
#include <functional>
#include <limits>
#include <string>
#include <string_view>
#include <system_error>
#include "gui/gui_log.h"
#include "gui/gui_text.h"
#include "engine/sizing.h"
#include "engine/suite.h"
#include "engine/types.h"

namespace ddr5::gui {

// Whether this process can get large pages at all. Read once: a process' privileges do not change while it runs.
enum class LargePageSupport {
    Available,   // the privilege is held; the allocation can still fail (not enough contiguous memory)
    NoPrivilege, // "Lock pages in memory" is not held by this process
    Unsupported  // the processor or Windows offers no large pages
};

// What the machine offers right now.
struct SystemInfo {
    int cpus = 1;
    u64 totalMB = 0;
    u64 availPhys = 0;   // bytes
    u64 availCommit = 0; // bytes
};

// The form as the window read it: the raw text of the two number fields (nothing is parsed or clamped by the window),
// the Megabytes field's origin, and the selected index of each list.
struct FormValues {
    std::wstring threadsText;
    std::wstring megabytesText;
    bool megabytesAuto = true; // the Megabytes field is empty or filled in by the program
    bool stopOnError = true;
    int cacheIndex = 0; // list order = enum order (gui_text.h)
    int rngIndex = 0;
    int suiteIndex = 0;
    bool stressFpu = false;
    bool allowUnlocked = false; // run even when the memory could not be locked into RAM (default: refuse)
    // The Limits page. Empty = no limit (for maxLogText: the engine's default).
    std::wstring loopsText;
    std::wstring minutesText;
    std::wstring coverageText;
    std::wstring maxLogText;
};

// What a finished run tells the status line.
struct DoneInfo {
    u64 errors = 0;
    bool logFailed = false; // a write to the log file failed (disk full...)
    bool stopRequested = false;
    bool slept = false; // the computer went to sleep during the run
    LogPlace logPlace = LogPlace::Normal;
};

inline constexpr u64 kMinMegabytes = 64; // the least a typed size may be, and the floor of the automatic one
// The strings in gui_text.h name these numbers; this keeps the two from drifting apart.
static_assert(sizing::kAutoPercent == 90 && sizing::kAutoFloor == 512 * sizing::kMB && kMinMegabytes == 64,
              "the texts of the Megabytes hints (gui_text.h) name these numbers");

// The largest value a Limits field takes (the engine would take more; these are sane limits for a GUI). 0 and empty
// mean "no limit" in all of them except Errors written, where empty is the engine's default and 0 is "all".
inline constexpr u64 kMaxLoops = 1000000;
inline constexpr u64 kMaxMinutes = 10000000; // the same as the command line's limit
inline constexpr u64 kMaxCoverage = 100;     // percent
inline constexpr u64 kMaxErrorsWritten = 1000000;

// ~90% of free RAM (sizing.h), rounded down to a multiple of two pieces per thread, at least 64 MB.
inline u64 auto_megabytes(int threads, u64 availPhys, u64 availCommit) {
    const u64 want = sizing::plan(0, availPhys, availCommit).bytes >> 20;
    const u64 step = static_cast<u64>(std::max(1, threads)) * 2;
    return std::max<u64>(want / step * step, kMinMegabytes);
}

// What the automatic memory size comes from, for the line under the Megabytes field.
enum class AutoSource {
    PercentOfFree,  // 90 % of the free memory
    FreeMinusFloor, // the free memory minus 512 MB (when that is less than 90 %)
    CommitLimit,    // the page file / commit limit is the smaller one
    Minimum         // almost nothing is free: the 64 MB floor
};

inline AutoSource auto_megabytes_source(int threads, const SystemInfo& sys) {
    const sizing::Plan p = sizing::plan(0, sys.availPhys, sys.availCommit);
    const u64 step = static_cast<u64>(std::max(1, threads)) * 2;
    if ((p.bytes >> 20) / step * step < kMinMegabytes)
        return AutoSource::Minimum;
    if (p.limited == sizing::Limit::Commit)
        return AutoSource::CommitLimit;
    const u64 percent = sys.availPhys / 100 * sizing::kAutoPercent;
    return percent <= sizing::minus_floor(sys.availPhys, sizing::kAutoFloor) ? AutoSource::PercentOfFree
                                                                             : AutoSource::FreeMinusFloor;
}

// ---- the number fields: parse, check, say what is wrong ----

enum class NumberKind {
    Empty,      // nothing, or only blanks
    Ok,         // digits only, fits in 64 bits
    NotANumber, // anything else: a letter, a sign, a decimal point, a blank inside ("12 34")
    TooBig      // digits only but more than 64 bits
};

struct ParsedNumber {
    NumberKind kind = NumberKind::Empty;
    u64 value = 0; // Ok: the number; TooBig: the largest u64
};

// The text of a field as a number. Only the digits 0-9 count (no sign, no thousands separator, no other script's
// digits), blanks at either end are ignored. Nothing is clamped: a number that does not fit says so.
inline ParsedNumber parse_number(std::wstring_view text) {
    const auto blank = [](wchar_t c) {
        return c == L' ' || c == L'\t' || c == L'\r' || c == L'\n';
    };
    while (!text.empty() && blank(text.front()))
        text.remove_prefix(1);
    while (!text.empty() && blank(text.back()))
        text.remove_suffix(1);
    ParsedNumber r;
    if (text.empty())
        return r;
    std::string digits;
    digits.reserve(text.size());
    for (const wchar_t c : text) {
        if (c < L'0' || c > L'9') {
            r.kind = NumberKind::NotANumber;
            return r;
        }
        digits.push_back(static_cast<char>(c));
    }
    u64 v = 0;
    const char* const last = digits.data() + digits.size();
    const std::from_chars_result res = std::from_chars(digits.data(), last, v);
    if (res.ec == std::errc::result_out_of_range) {
        r.kind = NumberKind::TooBig;
        r.value = std::numeric_limits<u64>::max();
    } else if (res.ec != std::errc() || res.ptr != last) {
        r.kind = NumberKind::NotANumber;
    } else {
        r.kind = NumberKind::Ok;
        r.value = v;
    }
    return r;
}

enum class FieldState {
    Automatic, // empty (or filled in by the program): the program picks the value
    Valid,     // a typed number inside the range
    NotANumber,
    TooSmall,
    TooLarge
};

struct FieldCheck {
    FieldState state = FieldState::Automatic;
    u64 value = 0; // Valid: the typed number
    u64 min = 0;   // the range a typed number must be in
    u64 max = 0;
    bool ok() const { return state == FieldState::Automatic || state == FieldState::Valid; }
};

// The most megabytes a typed size may be: what a run would be given (sizing::plan caps a request at a share of the free
// memory and of the commit limit), and never more than the machine has. At least kMinMegabytes.
inline u64 max_manual_megabytes(const SystemInfo& sys) {
    u64 cap = sizing::plan(std::numeric_limits<u64>::max(), sys.availPhys, sys.availCommit).bytes >> 20;
    if (sys.availPhys == 0 && sys.availCommit == 0) // plan() capped nothing
        cap = sys.totalMB;
    else if (sys.totalMB)
        cap = std::min(cap, sys.totalMB);
    return std::max(cap, kMinMegabytes);
}

// A typed number against [lo, hi]. Empty is the caller's business (it is Automatic here).
inline FieldCheck check_range(std::wstring_view text, u64 lo, u64 hi) {
    FieldCheck c;
    c.min = lo;
    c.max = hi;
    const ParsedNumber p = parse_number(text);
    switch (p.kind) {
    case NumberKind::Empty:
        c.state = FieldState::Automatic;
        break;
    case NumberKind::NotANumber:
        c.state = FieldState::NotANumber;
        break;
    case NumberKind::TooBig:
        c.state = FieldState::TooLarge;
        break;
    case NumberKind::Ok:
        c.value = p.value;
        c.state = p.value < lo ? FieldState::TooSmall : p.value > hi ? FieldState::TooLarge : FieldState::Valid;
        break;
    }
    return c;
}

// Threads: 1 up to the CPUs this process may use. A larger number is an error, not a silent change.
inline FieldCheck check_threads(std::wstring_view text, int cpus) {
    return check_range(text, 1, static_cast<u64>(std::max(1, cpus)));
}

// Megabytes: kMinMegabytes up to max_manual_megabytes(). `autoFilled`: the program wrote the text (the automatic
// size), so it is not input.
inline FieldCheck check_megabytes(std::wstring_view text, bool autoFilled, const SystemInfo& sys) {
    FieldCheck c = check_range(text, kMinMegabytes, max_manual_megabytes(sys));
    if (autoFilled) {
        c.state = FieldState::Automatic;
        c.value = 0;
    }
    return c;
}

// The whole form checked. The run* values are what a run would use; a field that is not ok counts as empty there, but
// a run must not start then (the window keeps Start disabled).
struct FormCheck {
    FieldCheck megabytes;
    FieldCheck threads;
    FieldCheck loops;
    FieldCheck minutes;
    FieldCheck coverage;
    FieldCheck maxLog;
    int runThreads = 1;
    u64 runMegabytes = kMinMegabytes;
    u64 runLoops = 0;
    u64 runMinutes = 0;
    u64 runCoverage = 0;
    u64 runMaxLog = 0;
    AutoSource autoSource = AutoSource::Minimum;
    bool limits_ok() const { return loops.ok() && minutes.ok() && coverage.ok() && maxLog.ok(); }
    bool ok() const { return megabytes.ok() && threads.ok() && limits_ok(); }
};

inline FormCheck validate_form(const FormValues& f, const SystemInfo& sys) {
    FormCheck c;
    c.threads = check_threads(f.threadsText, sys.cpus);
    c.megabytes = check_megabytes(f.megabytesText, f.megabytesAuto, sys);
    c.loops = check_range(f.loopsText, 0, kMaxLoops);
    c.minutes = check_range(f.minutesText, 0, kMaxMinutes);
    c.coverage = check_range(f.coverageText, 0, kMaxCoverage);
    c.maxLog = check_range(f.maxLogText, 0, kMaxErrorsWritten);
    c.runThreads = c.threads.state == FieldState::Valid ? static_cast<int>(c.threads.value) : std::max(1, sys.cpus);
    c.runMegabytes = c.megabytes.state == FieldState::Valid
                         ? c.megabytes.value
                         : auto_megabytes(c.runThreads, sys.availPhys, sys.availCommit);
    const auto typed = [](const FieldCheck& fc, u64 empty) {
        return fc.state == FieldState::Valid ? fc.value : empty;
    };
    c.runLoops = typed(c.loops, 0);
    c.runMinutes = typed(c.minutes, 0);
    c.runCoverage = typed(c.coverage, 0);
    c.runMaxLog = typed(c.maxLog, Settings().maxLog); // empty: the engine's default
    c.autoSource = auto_megabytes_source(c.runThreads, sys);
    return c;
}

// The line under a field: what the value is, or what is wrong and which range is valid.
inline std::wstring range_hint(const FieldCheck& f, const wchar_t* validSuffix) {
    const std::wstring lo = std::to_wstring(f.min), hi = std::to_wstring(f.max);
    switch (f.state) {
    case FieldState::NotANumber:
        return kHintWholeNumber + lo + kHintTo + hi + kHintEnd;
    case FieldState::TooSmall:
        return kHintTooSmall + lo + kHintEnd;
    case FieldState::TooLarge:
        return kHintTooLarge + hi + kHintEnd;
    case FieldState::Automatic:
    case FieldState::Valid:
        break;
    }
    return lo + kHintTo + hi + validSuffix;
}

inline std::wstring megabytes_hint(const FormCheck& c) {
    if (c.megabytes.state != FieldState::Automatic)
        return range_hint(c.megabytes, kHintManualMb);
    switch (c.autoSource) {
    case AutoSource::PercentOfFree:
        return kHintAutoPercent;
    case AutoSource::FreeMinusFloor:
        return kHintAutoFloor;
    case AutoSource::CommitLimit:
        return kHintAutoCommit;
    case AutoSource::Minimum:
        break;
    }
    return kHintAutoMinimum;
}

inline std::wstring threads_hint(const FormCheck& c) {
    if (c.threads.state == FieldState::Automatic)
        return kHintAutoThreadsPre + std::to_wstring(c.runThreads) + kHintAutoThreadsPost;
    return range_hint(c.threads, kHintEnd);
}

// The two lines under the Limits fields: the first field that is wrong (named, because the lines are shared), or how
// the empty fields are read.
inline std::wstring limits_hint(const FormCheck& c) {
    if (!c.loops.ok())
        return kNameLoops + range_hint(c.loops, kHintEnd);
    if (!c.minutes.ok())
        return kNameMinutes + range_hint(c.minutes, kHintEnd);
    if (!c.coverage.ok())
        return kNameCoverage + range_hint(c.coverage, kHintEnd);
    if (!c.maxLog.ok())
        return kNameMaxLog + range_hint(c.maxLog, kHintEnd);
    return kHintLimitsOk;
}

// A field's tooltip: what it is, then the range a typed number must be in.
inline std::wstring field_tip(const wchar_t* what, const FieldCheck& f) {
    return std::wstring(what) + kTipAllowed + std::to_wstring(f.min) + kHintTo + std::to_wstring(f.max) + kHintEnd;
}

// The error count as shown: above zero it also says so in words.
inline std::wstring errors_text(u64 errors) {
    std::wstring s = std::to_wstring(errors);
    if (errors)
        s += kErrorsSuffix;
    return s;
}

// The engine refused to start because the memory could not be locked (its last line names the command line option
// that overrides it). The GUI words that for its own check box.
inline bool refused_for_unlocked_memory(const std::string& lastEngineLine) {
    return lastEngineLine.find("--allow-unlocked") != std::string::npos;
}

// The engine settings for the form. The caller starts a run only when validate_form(f, sys).ok(); a field that is not
// ok counts as empty here. Not in the form (command line only): the flush mode, the seed, the test filter, the seconds
// per test and the log file name. Large pages are always asked for.
inline Settings settings_from_form(const FormValues& f, const SystemInfo& sys) {
    const FormCheck c = validate_form(f, sys);
    Settings s;
    s.threads = c.runThreads;
    s.megabytes = c.runMegabytes;
    s.stopOnError = f.stopOnError;
    s.cacheMode = static_cast<CacheMode>(std::max(0, f.cacheIndex));
    s.rngMode = static_cast<Rng>(std::max(0, f.rngIndex));
    s.suite = static_cast<SuiteSet>(std::max(0, f.suiteIndex));
    s.stressFpu = f.stressFpu;
    s.largePages = true;
    s.allowUnlocked = f.allowUnlocked;
    s.loops = c.runLoops;
    s.minutes = static_cast<double>(c.runMinutes);
    s.coverageStop = c.runCoverage;
    s.maxLog = c.runMaxLog;
    return s;
}

// ---- the run: state, outcome, and what the window shows for them ----

enum class UiState {
    Idle,     // no run yet
    Starting, // the worker runs, the memory is not allocated yet
    Running,
    Stopping, // a stop was asked for and the run has not ended
    Done      // the last run ended (or could not start)
};

// How the last run ended.
enum class RunOutcome { None, Finished, ErrorsFound, CouldNotStart, InternalError, Stopped };

// run_suite()'s exit code (suite.h) as an outcome. A stop the user asked for is never "finished". A stop that cuts
// the allocation short makes the engine report "could not start"; that is the stop, not a failure.
inline RunOutcome outcome_of(int rc, bool stopRequested) {
    switch (rc) {
    case 0:
        return stopRequested ? RunOutcome::Stopped : RunOutcome::Finished;
    case 1:
        return RunOutcome::ErrorsFound;
    case 2:
        return stopRequested ? RunOutcome::Stopped : RunOutcome::CouldNotStart;
    case kExitIncomplete:
        return RunOutcome::Stopped;
    default: // 3, and any code the engine does not document
        return RunOutcome::InternalError;
    }
}

// What the state is derived from: the StopGate, whether memory was allocated, and the last outcome.
inline UiState ui_state(bool running, bool stopping, bool allocated, RunOutcome last) {
    if (running)
        return stopping ? UiState::Stopping : allocated ? UiState::Running : UiState::Starting;
    return last == RunOutcome::None ? UiState::Idle : UiState::Done;
}

// The status text of an ended run.
inline const wchar_t* outcome_text(RunOutcome outcome, const DoneInfo& d) {
    switch (outcome) {
    case RunOutcome::Finished:
        return kFinished;
    case RunOutcome::Stopped:
        return kStopped;
    case RunOutcome::CouldNotStart:
        return kCouldNotStart;
    case RunOutcome::InternalError:
        return d.errors ? kInternalErrorWithErrors : kInternalError;
    case RunOutcome::ErrorsFound:
        if (d.logFailed)
            return kErrorsLogIncomplete;
        if (d.stopRequested)
            return kStoppedWithErrors;
        switch (d.logPlace) {
        case LogPlace::Normal:
            return kErrorsSeeLog;
        case LogPlace::Temp:
            return kErrorsLogInTemp;
        case LogPlace::None:
            break;
        }
        return kErrorsNoLog;
    case RunOutcome::None:
        break;
    }
    return L"";
}

// A path broken into lines that each satisfy `fits`: a static control wraps at blanks only, and a path often has none.
// A line ends after the last separator that still fits; a name too long for a line is cut where it stops fitting.
inline std::wstring wrap_path(std::wstring_view path, const std::function<bool(std::wstring_view)>& fits) {
    std::wstring out;
    while (!path.empty() && !fits(path)) {
        std::size_t n = 1; // at least one character per line, so this ends whatever `fits` says
        while (n < path.size() && fits(path.substr(0, n + 1)))
            ++n;
        const std::size_t sep = path.substr(0, n).find_last_of(L"\\/");
        if (sep != std::wstring_view::npos)
            n = sep + 1;
        out += path.substr(0, n);
        path.remove_prefix(n);
        if (!path.empty())
            out += L'\n';
    }
    out += path;
    return out;
}

// The line on the Output page that says where the log goes: the path, with a note when the usual folder was not
// usable, or that there is no log file.
inline std::wstring log_file_line(LogPlace place, const std::wstring& path) {
    if (place == LogPlace::None || path.empty())
        return kLogFileNone;
    std::wstring line = std::wstring(kLogFilePrefix) + path;
    if (place == LogPlace::Temp)
        line += kLogFileInTemp;
    return line;
}

struct UiInput {
    UiState state = UiState::Idle;
    bool formOk = true;        // every field is valid
    bool forceOffered = false; // the stop takes so long that Force quit is offered
    bool closing = false;      // the window closes when the run ends
    std::wstring testName;     // the running test
    RunOutcome outcome = RunOutcome::None;
    DoneInfo done;
};

// Everything the state decides about the window.
struct UiView {
    bool fieldsEnabled = true;
    const wchar_t* startText = kStart;
    bool startEnabled = true;
    std::wstring status;
};

inline UiView ui_view(const UiInput& in) {
    UiView v;
    switch (in.state) {
    case UiState::Idle:
    case UiState::Done:
        v.startEnabled = in.formOk;
        if (in.state == UiState::Done) {
            v.status = outcome_text(in.outcome, in.done);
            if (in.done.slept && !v.status.empty())
                v.status += kSleptSuffix;
        }
        break;
    case UiState::Starting:
    case UiState::Running:
        v.fieldsEnabled = false;
        v.startText = kStop;
        v.status = in.state == UiState::Starting ? std::wstring(kAllocating) : in.testName;
        break;
    case UiState::Stopping:
        v.fieldsEnabled = false;
        v.startText = in.forceOffered ? kForceQuit : kStopping;
        v.startEnabled = in.forceOffered;
        v.status = in.forceOffered ? kStuck : in.closing ? kStoppingThenClosing : kStopping;
        break;
    }
    return v;
}

// The window's timer ticks twice a second while a run goes. A gap this long between two ticks (on a clock that counts
// time asleep) means the computer slept or was suspended; Modern Standby does not always announce it.
inline constexpr u64 kSleepGapMs = 60000;
inline bool slept_between(u64 previousTickMs, u64 nowMs) {
    return previousTickMs != 0 && nowMs > previousTickMs && nowMs - previousTickMs >= kSleepGapMs;
}

// The memory lines of the "Test status" box; "-" until the run has allocated its memory. Large pages that cannot be had
// say so, with the reason, before a run too.
struct MemoryView {
    std::wstring tested = kNotKnown;
    std::wstring locked = kNotKnown;
    std::wstring largePages = kNotKnown;
};

inline MemoryView memory_view(u64 regionBytes, bool locked, bool largePages,
                              LargePageSupport support = LargePageSupport::Available) {
    MemoryView v;
    if (support == LargePageSupport::NoPrivilege)
        v.largePages = kNoPrivilege;
    else if (support == LargePageSupport::Unsupported)
        v.largePages = kNoLargePageSupport;
    if (!regionBytes)
        return v;
    v.tested = std::to_wstring(regionBytes >> 20) + L" MB";
    v.locked = locked ? kYes : kNo;
    if (largePages)
        v.largePages = kYes;
    else if (support == LargePageSupport::Available)
        v.largePages = kNoneObtained;
    return v;
}

// The text behind the large pages button: what is the case for this process, then how to change it.
inline std::wstring large_pages_help(LargePageSupport support) {
    switch (support) {
    case LargePageSupport::NoPrivilege:
        return std::wstring(kHelpNoPrivilege) + kHelpGetPrivilege;
    case LargePageSupport::Unsupported:
        return kHelpUnsupported;
    case LargePageSupport::Available:
        break;
    }
    return kHelpAvailable;
}

// The smoke test (--selftest): a short run of the quick set on kSelftestMegabytes, stopped after a few seconds.
inline constexpr u64 kSelftestMegabytes = 64;

// What the window's texts must say after it; empty when they do, else what is wrong.
inline std::string selftest_failure(std::wstring_view status, std::wstring_view tested, std::wstring_view errors,
                                    bool hasOutput) {
    if (status != kStopped && status != kFinished)
        return "status is neither Stopped nor Finished";
    if (tested != std::to_wstring(kSelftestMegabytes) + L" MB")
        return "tested memory is not the size asked for";
    if (errors != kZero)
        return "error count is not 0";
    if (!hasOutput)
        return "the run wrote no text";
    return std::string();
}

// Line ends as a Windows edit control and the clipboard want them.
inline std::wstring to_crlf(std::wstring_view text) {
    std::wstring r;
    r.reserve(text.size() + text.size() / 32);
    wchar_t prev = 0;
    for (const wchar_t c : text) {
        if (c == L'\n' && prev != L'\r')
            r += L'\r';
        r += c;
        prev = c;
    }
    return r;
}

// What "Copy to clipboard" puts there: the values of the status box, then the engine's output.
struct ResultFields {
    std::wstring status;
    MemoryView memory;
    std::wstring duration;
    std::wstring pages;
    std::wstring errors;
};

inline std::wstring result_text(const ResultFields& f, std::wstring_view output) {
    std::wstring r;
    const auto line = [&r](const wchar_t* label, const std::wstring& value) {
        r += label;
        r += L' ';
        r += value;
        r += L'\n';
    };
    r += kAppTitle;
    r += L": ";
    r += f.status;
    r += L'\n';
    line(kLabelTested, f.memory.tested);
    line(kLabelLocked, f.memory.locked);
    line(kLabelLargePages, f.memory.largePages);
    line(kLabelDuration, f.duration);
    line(kLabelPages, f.pages);
    line(kLabelErrors, f.errors);
    r += L'\n';
    r += output;
    return to_crlf(r);
}

} // namespace ddr5::gui
