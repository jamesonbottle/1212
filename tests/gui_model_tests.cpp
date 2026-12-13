// gui_model_tests.cpp - unit tests for the gui model module.
#include "test_harness.h"
#include <cwchar>
#include <limits>
#include "gui/gui_model.h"

// Input checking of the GUI's number fields (gui_model.h): parsing, ranges, the lines under the fields, and the
// settings built from a checked form. Pure logic, so it runs on every platform.
TEST_CASE("gui_model.gui_input") {
    using namespace ddr5::gui;

    // parse_number: digits only, blanks at the ends are ignored, nothing is clamped or guessed
    struct P {
        const wchar_t* text;
        NumberKind kind;
        u64 value;
    };
    const P cases[] = {
        {L"", NumberKind::Empty, 0},
        {L"   ", NumberKind::Empty, 0},
        {L"\t\r\n", NumberKind::Empty, 0},
        {L"0", NumberKind::Ok, 0},
        {L"007", NumberKind::Ok, 7},
        {L"12", NumberKind::Ok, 12},
        {L" 12 ", NumberKind::Ok, 12},
        {L"18446744073709551615", NumberKind::Ok, std::numeric_limits<u64>::max()},
        {L"18446744073709551616", NumberKind::TooBig, std::numeric_limits<u64>::max()},
        {L"99999999999999999999999999999999999999", NumberKind::TooBig, std::numeric_limits<u64>::max()},
        {L"abc", NumberKind::NotANumber, 0},
        {L"-5", NumberKind::NotANumber, 0},
        {L"+5", NumberKind::NotANumber, 0},
        {L"12 34", NumberKind::NotANumber, 0},
        {L"12\t34", NumberKind::NotANumber, 0},
        {L"1,000", NumberKind::NotANumber, 0},
        {L"1.5", NumberKind::NotANumber, 0},
        {L"1e3", NumberKind::NotANumber, 0},
        {L"0x10", NumberKind::NotANumber, 0},
        {L"12a", NumberKind::NotANumber, 0},
        {L"\xFF11\xFF12", NumberKind::NotANumber, 0}, // full-width digits are not digits here
        {L"\x0661", NumberKind::NotANumber, 0},       // Arabic-Indic digit
    };
    for (const P& c : cases) {
        const ParsedNumber r = parse_number(c.text);
        CHECK_MESSAGE((r.kind == c.kind && r.value == c.value),
                      "parse_number(\"" << wtext(c.text) << "\"): kind " << static_cast<int>(r.kind) << " value "
                                        << static_cast<unsigned long long>(r.value));
    }
    // a very long paste is judged like any other text, whole
    CHECK_MESSAGE(parse_number(std::wstring(100000, L'7')).kind == NumberKind::TooBig, "100000 digits are too big");
    CHECK_MESSAGE(parse_number(std::wstring(100000, L'x')).kind == NumberKind::NotANumber,
                  "100000 letters are no number");

    // Threads: 1 .. cpus, empty = every CPU, no silent change
    const int cpus = 8;
    struct T {
        const wchar_t* text;
        FieldState state;
        u64 value;
    };
    const T thr[] = {
        {L"", FieldState::Automatic, 0},
        {L"  ", FieldState::Automatic, 0},
        {L"1", FieldState::Valid, 1},
        {L"8", FieldState::Valid, 8},
        {L"08", FieldState::Valid, 8},
        {L"0", FieldState::TooSmall, 0},
        {L"9", FieldState::TooLarge, 9},
        {L"256", FieldState::TooLarge, 256},
        {L"99999999999999999999999", FieldState::TooLarge, 0},
        {L"abc", FieldState::NotANumber, 0},
        {L"-5", FieldState::NotANumber, 0},
        {L"12 34", FieldState::NotANumber, 0},
    };
    for (const T& c : thr) {
        const FieldCheck r = check_threads(c.text, cpus);
        CHECK_MESSAGE((r.state == c.state && r.value == c.value && r.min == 1 && r.max == 8),
                      "check_threads(\"" << wtext(c.text) << "\"): state " << static_cast<int>(r.state) << " value "
                                         << static_cast<unsigned long long>(r.value) << " range "
                                         << static_cast<unsigned long long>(r.min) << ".."
                                         << static_cast<unsigned long long>(r.max));
        CHECK_MESSAGE(r.ok() == (c.state == FieldState::Automatic || c.state == FieldState::Valid),
                      "ok() of \"" << wtext(c.text) << "\"");
    }
    CHECK_MESSAGE(
        (check_threads(L"1", 1).state == FieldState::Valid && check_threads(L"2", 1).state == FieldState::TooLarge),
        "one CPU: 1 is the only thread count");
    CHECK_MESSAGE(check_threads(L"1", 0).state == FieldState::Valid, "a failed CPU count still allows one thread");

    // Megabytes: 64 .. what sizing::plan allows (and not more than the machine has)
    SystemInfo sys;
    sys.cpus = cpus;
    sys.totalMB = 16384;
    sys.availPhys = 8ull << 30;
    sys.availCommit = 20ull << 30;
    const u64 planMB = sizing::plan(std::numeric_limits<u64>::max(), sys.availPhys, sys.availCommit).bytes >> 20;
    const u64 maxMB = max_manual_megabytes(sys);
    CHECK_MESSAGE((maxMB == planMB && maxMB >= 64 && maxMB < sys.totalMB),
                  "manual maximum " << static_cast<unsigned long long>(maxMB) << ", plan allows "
                                    << static_cast<unsigned long long>(planMB));
    const std::wstring atMax = std::to_wstring(maxMB), overMax = std::to_wstring(maxMB + 1);
    CHECK_MESSAGE(check_megabytes(L"64", false, sys).state == FieldState::Valid, "64 MB is the least");
    CHECK_MESSAGE(check_megabytes(L"63", false, sys).state == FieldState::TooSmall, "63 MB is too small");
    CHECK_MESSAGE(check_megabytes(L"0", false, sys).state == FieldState::TooSmall, "0 MB is too small");
    CHECK_MESSAGE(check_megabytes(atMax, false, sys).state == FieldState::Valid, "the maximum itself is valid");
    CHECK_MESSAGE(check_megabytes(overMax, false, sys).state == FieldState::TooLarge, "one more than the maximum");
    CHECK_MESSAGE(check_megabytes(L"99999999999999999999999", false, sys).state == FieldState::TooLarge,
                  "a huge number");
    CHECK_MESSAGE(check_megabytes(L"abc", false, sys).state == FieldState::NotANumber, "letters");
    CHECK_MESSAGE(check_megabytes(L"-5", false, sys).state == FieldState::NotANumber, "a minus sign");
    CHECK_MESSAGE(check_megabytes(L"12 34", false, sys).state == FieldState::NotANumber, "a pasted \"12 34\"");
    CHECK_MESSAGE(check_megabytes(L"", false, sys).state == FieldState::Automatic, "empty is automatic");
    CHECK_MESSAGE(check_megabytes(L"abc", true, sys).state == FieldState::Automatic,
                  "program-filled text is not input");
    CHECK_MESSAGE(check_megabytes(L"4096", false, sys).value == 4096, "a valid size keeps its value");
    {
        SystemInfo noFree = sys; // the free-memory query failed: only the machine's total limits
        noFree.availPhys = noFree.availCommit = 0;
        CHECK_MESSAGE(max_manual_megabytes(noFree) == sys.totalMB,
                      "without free-memory numbers the total is the limit");
        noFree.totalMB = 0;
        CHECK_MESSAGE(max_manual_megabytes(noFree) == kMinMegabytes,
                      "without any numbers the range is just the minimum");
    }

    // the whole form: one bad field blocks, the other still reports
    FormValues f;
    f.threadsText = L"4";
    f.megabytesText = L"1024";
    f.megabytesAuto = false;
    FormCheck c = validate_form(f, sys);
    CHECK_MESSAGE((c.ok() && c.runThreads == 4 && c.runMegabytes == 1024),
                  "valid form: " << c.runThreads << " threads, " << static_cast<unsigned long long>(c.runMegabytes)
                                 << " MB");
    f.threadsText = L"abc";
    c = validate_form(f, sys);
    CHECK_MESSAGE((!c.ok() && c.megabytes.ok() && !c.threads.ok()),
                  "bad threads block Start, megabytes are still fine");
    f.threadsText = L"4";
    f.megabytesText = L"12 34";
    c = validate_form(f, sys);
    CHECK_MESSAGE((!c.ok() && !c.megabytes.ok() && c.threads.ok()),
                  "bad megabytes block Start, threads are still fine");
    f.threadsText = L"0";
    c = validate_form(f, sys);
    CHECK_MESSAGE((!c.megabytes.ok() && !c.threads.ok()), "both fields can be bad at once");

    // automatic: empty threads = every CPU; the size follows the thread count and says where it comes from
    f = FormValues();
    f.threadsText = L"";
    f.megabytesText = L"";
    c = validate_form(f, sys);
    CHECK_MESSAGE((c.ok() && c.runThreads == cpus), "empty threads run every CPU");
    CHECK_MESSAGE(c.runMegabytes == auto_megabytes(cpus, sys.availPhys, sys.availCommit), "automatic size");
    CHECK_MESSAGE(c.autoSource == AutoSource::PercentOfFree, "8 GB free: 90 % of it is the limit");
    {
        SystemInfo lowFree = sys;
        lowFree.availPhys = 2ull << 30; // 90 % of 2 GB is more than 2 GB minus 512 MB
        CHECK_MESSAGE(auto_megabytes_source(cpus, lowFree) == AutoSource::FreeMinusFloor,
                      "little free memory: minus 512 MB");
        SystemInfo lowCommit = sys;
        lowCommit.availCommit = 1ull << 30;
        CHECK_MESSAGE(auto_megabytes_source(cpus, lowCommit) == AutoSource::CommitLimit,
                      "commit limit is the smaller one");
        SystemInfo none = sys;
        none.availPhys = none.availCommit = 0;
        CHECK_MESSAGE(auto_megabytes_source(cpus, none) == AutoSource::Minimum, "nothing free: the 64 MB floor");
        CHECK_MESSAGE(auto_megabytes(cpus, 0, 0) == kMinMegabytes, "automatic size never below 64 MB");
    }

    // the lines under the fields: what is wrong, and the range that is valid
    const auto has = [](const std::wstring& hay, const std::wstring& needle) {
        return hay.find(needle) != std::wstring::npos;
    };
    f.threadsText = L"9";
    f.megabytesText = overMax;
    f.megabytesAuto = false;
    c = validate_form(f, sys);
    CHECK_MESSAGE((has(threads_hint(c), L"Too large") && has(threads_hint(c), L"8")),
                  "threads over the CPUs: say the most");
    CHECK_MESSAGE((has(megabytes_hint(c), L"Too large") && has(megabytes_hint(c), atMax)),
                  "megabytes over the plan: say the most");
    f.threadsText = L"0";
    f.megabytesText = L"1";
    c = validate_form(f, sys);
    CHECK_MESSAGE((has(threads_hint(c), L"Too small") && has(threads_hint(c), L"1")), "0 threads: say the least");
    CHECK_MESSAGE((has(megabytes_hint(c), L"Too small") && has(megabytes_hint(c), L"64")), "1 MB: say the least");
    f.threadsText = L"abc";
    f.megabytesText = L"-5";
    c = validate_form(f, sys);
    CHECK_MESSAGE((has(threads_hint(c), L"Whole number") && has(threads_hint(c), L"1 to 8")), "letters: say the range");
    CHECK_MESSAGE((has(megabytes_hint(c), L"Whole number") && has(megabytes_hint(c), L"64 to " + atMax)),
                  "a minus sign: say the range");
    f.threadsText = L"4";
    f.megabytesText = L"1024";
    c = validate_form(f, sys);
    CHECK_MESSAGE((has(threads_hint(c), L"1 to 8") && has(megabytes_hint(c), L"64 to " + atMax)),
                  "valid: the range is shown");
    f.threadsText = L"";
    f.megabytesText = L"";
    f.megabytesAuto = true;
    c = validate_form(f, sys);
    CHECK_MESSAGE((has(threads_hint(c), L"Automatic") && has(threads_hint(c), L"8")),
                  "empty threads: automatic, how many");
    CHECK_MESSAGE((has(megabytes_hint(c), L"Automatic") && has(megabytes_hint(c), L"90 %")),
                  "automatic size names its source");
    for (const FieldState st : {FieldState::NotANumber, FieldState::TooSmall, FieldState::TooLarge}) {
        FieldCheck fc;
        fc.state = st;
        fc.min = 1;
        fc.max = 9;
        CHECK_MESSAGE((!range_hint(fc, kHintEnd).empty() && !fc.ok()),
                      "state " << static_cast<int>(st) << " has a message and is not ok");
    }

    // settings from a checked form: typed values go through unchanged, the GUI's fixed options stay as they were
    f = FormValues();
    f.threadsText = L"3";
    f.megabytesText = L"2048";
    f.megabytesAuto = false;
    f.stopOnError = false;
    f.cacheIndex = 1;
    f.rngIndex = 2;
    f.suiteIndex = 1;
    f.stressFpu = true;
    Settings s = settings_from_form(f, sys);
    CHECK_MESSAGE((s.threads == 3 && s.megabytes == 2048),
                  "typed values: " << s.threads << " threads, " << static_cast<unsigned long long>(s.megabytes)
                                   << " MB");
    CHECK_MESSAGE((!s.stopOnError && s.stressFpu && s.largePages), "other settings");
    CHECK_MESSAGE(!s.allowUnlocked, "unlocked memory is off unless the box is ticked (it used to be forced on)");
    CHECK_MESSAGE((s.loops == 0 && s.minutes == 0 && s.coverageStop == 0 && s.maxLog == Settings().maxLog),
                  "empty limits: run until stopped, the engine's default for the errors written");
    CHECK_MESSAGE(
        (static_cast<int>(s.cacheMode) == 1 && static_cast<int>(s.rngMode) == 2 && static_cast<int>(s.suite) == 1),
        "list choices");
    f.megabytesText = L"";
    f.megabytesAuto = true;
    s = settings_from_form(f, sys);
    CHECK_MESSAGE((s.threads == 3 && s.megabytes == auto_megabytes(3, sys.availPhys, sys.availCommit)),
                  "automatic size for 3 threads");
    CHECK_MESSAGE(s.megabytes % 6 == 0, "automatic size is whole pieces for 3 threads");
    // the Limits page and the unlocked-memory box
    f.allowUnlocked = true;
    f.loopsText = L"5";
    f.minutesText = L"90";
    f.coverageText = L"100";
    f.maxLogText = L"0";
    s = settings_from_form(f, sys);
    CHECK_MESSAGE((s.allowUnlocked && s.loops == 5 && s.minutes == 90.0 && s.coverageStop == 100 && s.maxLog == 0),
                  "limits: loops " << static_cast<unsigned long long>(s.loops) << ", minutes " << s.minutes
                                   << ", coverage " << static_cast<unsigned long long>(s.coverageStop) << ", max log "
                                   << static_cast<unsigned long long>(s.maxLog));
    c = validate_form(f, sys);
    CHECK_MESSAGE((c.ok() && c.limits_ok() && limits_hint(c) == kHintLimitsOk), "valid limits: the usual line");
    struct L {
        const wchar_t* loops;
        const wchar_t* minutes;
        const wchar_t* coverage;
        const wchar_t* maxLog;
        const wchar_t* named; // the line must start with this field's name; nullptr = all fine
    };
    const L limits[] = {
        {L"", L"", L"", L"", nullptr},
        {L"0", L"0", L"0", L"0", nullptr},
        {L"1000000", L"10000000", L"100", L"1000000", nullptr},
        {L"1000001", L"", L"", L"", kNameLoops},
        {L"abc", L"", L"", L"", kNameLoops},
        {L"", L"10000001", L"", L"", kNameMinutes},
        {L"", L"-5", L"", L"", kNameMinutes},
        {L"", L"", L"101", L"", kNameCoverage},
        {L"", L"", L"12 34", L"", kNameCoverage},
        {L"", L"", L"", L"1000001", kNameMaxLog},
        {L"", L"", L"", L"99999999999999999999999", kNameMaxLog},
        {L"x", L"y", L"z", L"w", kNameLoops}, // several wrong: the first one is named
    };
    for (const L& l : limits) {
        FormValues g;
        g.loopsText = l.loops;
        g.minutesText = l.minutes;
        g.coverageText = l.coverage;
        g.maxLogText = l.maxLog;
        const FormCheck gc = validate_form(g, sys);
        CHECK_MESSAGE(gc.limits_ok() == (l.named == nullptr),
                      "limits \"" << wtext(l.loops) << "\" \"" << wtext(l.minutes) << "\" \"" << wtext(l.coverage)
                                  << "\" \"" << wtext(l.maxLog) << "\": ok " << gc.limits_ok());
        CHECK_MESSAGE(gc.ok() == gc.limits_ok(), "the Limits page alone decides here (the other fields are empty)");
        const std::wstring h = limits_hint(gc);
        if (l.named)
            CHECK_MESSAGE((h.rfind(l.named, 0) == 0 && h.size() > wcslen(l.named)),
                          "hint \"" << wtext(h.c_str()) << "\" must start with \"" << wtext(l.named) << "\"");
        else
            CHECK_MESSAGE(h == kHintLimitsOk, "valid limits show the usual line");
    }
    CHECK_MESSAGE(refused_for_unlocked_memory("fix the limit, lower -mb, or pass --allow-unlocked to run anyway\n"),
                  "the engine's refusal for unlocked memory is recognised");
    CHECK_MESSAGE((!refused_for_unlocked_memory("allocation of 4096 MB failed\n") && !refused_for_unlocked_memory("")),
                  "other start failures are not taken for it");

    f.threadsText = L"abc"; // never started like this; it must not give nonsense
    s = settings_from_form(f, sys);
    CHECK_MESSAGE((s.threads == cpus && s.megabytes >= 64), "an invalid field counts as automatic");
}

// The run's state machine: what an exit code means, which state follows, and what the window shows in it.
TEST_CASE("gui_model.run_state") {
    using namespace ddr5::gui;
    CHECK(outcome_of(0, false) == RunOutcome::Finished);
    CHECK(outcome_of(1, false) == RunOutcome::ErrorsFound);
    CHECK(outcome_of(2, false) == RunOutcome::CouldNotStart);
    CHECK(outcome_of(3, false) == RunOutcome::InternalError);
    CHECK(outcome_of(ddr5::kExitIncomplete, true) == RunOutcome::Stopped);
    CHECK(outcome_of(99, false) == RunOutcome::InternalError);
    // a stop the user asked for is never "finished"; errors and internal errors still win over it
    CHECK(outcome_of(0, true) == RunOutcome::Stopped);
    CHECK(outcome_of(2, true) == RunOutcome::Stopped);
    CHECK(outcome_of(1, true) == RunOutcome::ErrorsFound);
    CHECK(outcome_of(3, true) == RunOutcome::InternalError);

    CHECK(ui_state(false, false, false, RunOutcome::None) == UiState::Idle);
    CHECK(ui_state(true, false, false, RunOutcome::None) == UiState::Starting);
    CHECK(ui_state(true, false, true, RunOutcome::None) == UiState::Running);
    CHECK(ui_state(true, true, true, RunOutcome::None) == UiState::Stopping);
    CHECK(ui_state(false, false, true, RunOutcome::Finished) == UiState::Done);

    // only "finished" says so
    for (const RunOutcome o :
         {RunOutcome::ErrorsFound, RunOutcome::CouldNotStart, RunOutcome::InternalError, RunOutcome::Stopped})
        CHECK((std::wstring(outcome_text(o, DoneInfo{})) != kFinished));
    CHECK((std::wstring(outcome_text(RunOutcome::InternalError, DoneInfo{})) == kInternalError));
    DoneInfo d;
    d.errors = 3;
    CHECK((std::wstring(outcome_text(RunOutcome::ErrorsFound, d)) == kErrorsSeeLog));
    d.logPlace = LogPlace::None;
    CHECK((std::wstring(outcome_text(RunOutcome::ErrorsFound, d)) == kErrorsNoLog));
    d.stopRequested = true;
    CHECK((std::wstring(outcome_text(RunOutcome::ErrorsFound, d)) == kStoppedWithErrors));
    d.logFailed = true;
    CHECK((std::wstring(outcome_text(RunOutcome::ErrorsFound, d)) == kErrorsLogIncomplete));

    // the line that names the log file
    const std::wstring path = L"C:\\Users\\a\\AppData\\Local\\ddr5ramtest\\ddr5ramtest.log";
    CHECK((log_file_line(LogPlace::Normal, path) == std::wstring(kLogFilePrefix) + path));
    CHECK((log_file_line(LogPlace::Temp, path) == std::wstring(kLogFilePrefix) + path + kLogFileInTemp));
    CHECK((log_file_line(LogPlace::None, path) == kLogFileNone));
    CHECK((log_file_line(LogPlace::Normal, L"") == kLogFileNone)); // a place without a path is no log

    UiInput in;
    in.formOk = false;
    CHECK(!ui_view(in).startEnabled);
    CHECK(ui_view(in).fieldsEnabled);
    in.state = UiState::Running;
    in.testName = L"march";
    UiView v = ui_view(in);
    CHECK((!v.fieldsEnabled && v.startEnabled && v.startText == std::wstring(kStop) && v.status == L"march"));
    in.state = UiState::Stopping;
    CHECK(!ui_view(in).startEnabled);
    in.forceOffered = true;
    v = ui_view(in);
    CHECK((v.startEnabled && v.startText == std::wstring(kForceQuit) && v.status == kStuck));

    CHECK((memory_view(0, true, true).tested == kNotKnown));
    const MemoryView m = memory_view(3ull << 30, true, false);
    CHECK((m.tested == L"3072 MB" && m.locked == kYes && m.largePages == kNoneObtained));

    CHECK((to_crlf(L"a\nb\r\nc") == L"a\r\nb\r\nc"));
    ResultFields f;
    f.status = kFinished;
    f.memory = m;
    const std::wstring text = result_text(f, L"engine line\n");
    CHECK((text.find(L"Finished\r\n") != std::wstring::npos));
    CHECK((text.find(L"3072 MB\r\n") != std::wstring::npos));
    CHECK((text.find(L"\r\n\r\nengine line\r\n") != std::wstring::npos));
}

// Large pages that cannot be had are reported with the reason, before a run and after it (point 11).
TEST_CASE("gui_model.large_pages") {
    using namespace ddr5::gui;
    using S = LargePageSupport;
    const u64 gb = 1ull << 30;
    CHECK((memory_view(0, false, false, S::Available).largePages == kNotKnown));
    CHECK((memory_view(0, false, false, S::NoPrivilege).largePages == kNoPrivilege));
    CHECK((memory_view(gb, true, false, S::NoPrivilege).largePages == kNoPrivilege));
    CHECK((memory_view(0, false, false, S::Unsupported).largePages == kNoLargePageSupport));
    CHECK((memory_view(gb, true, false, S::Available).largePages == kNoneObtained));
    CHECK((memory_view(gb, true, true, S::Available).largePages == kYes));
    CHECK((large_pages_help(S::NoPrivilege).find(L"secpol.msc") != std::wstring::npos));
    CHECK((large_pages_help(S::Available).find(L"secpol.msc") == std::wstring::npos));
    CHECK((large_pages_help(S::Unsupported) == kHelpUnsupported));
}

// A run that slept through part of itself says so (point 13).
TEST_CASE("gui_model.sleep") {
    using namespace ddr5::gui;
    CHECK(!slept_between(0, 1000000)); // no earlier tick
    CHECK(!slept_between(1000, 1500)); // a normal tick
    CHECK(!slept_between(1000, 1000 + kSleepGapMs - 1));
    CHECK(slept_between(1000, 1000 + kSleepGapMs));
    UiInput in;
    in.state = UiState::Done;
    in.outcome = RunOutcome::Finished;
    in.done.slept = true;
    CHECK((ui_view(in).status == std::wstring(kFinished) + kSleptSuffix));
    in.done.slept = false;
    CHECK((ui_view(in).status == std::wstring(kFinished)));
}

// Tooltips carry the unit and the range; the error count says "errors" in words too (point 12).
TEST_CASE("gui_model.accessibility_texts") {
    using namespace ddr5::gui;
    const FieldCheck c = check_threads(L"", 8);
    CHECK((field_tip(kTipThreads, c) == std::wstring(kTipThreads) + L"Allowed: 1 to 8."));
    CHECK((errors_text(0) == L"0"));
    CHECK((errors_text(3) == L"3 - errors found"));
}

// What the smoke test (--selftest) accepts as a good run (point 14).
TEST_CASE("gui_model.selftest_verdict") {
    using namespace ddr5::gui;
    CHECK(selftest_failure(kStopped, L"64 MB", L"0", true).empty());
    CHECK(selftest_failure(kFinished, L"64 MB", L"0", true).empty());
    CHECK(!selftest_failure(kCouldNotStart, L"64 MB", L"0", true).empty());
    CHECK(!selftest_failure(kStopped, kNotKnown, L"0", true).empty());
    CHECK(!selftest_failure(kStopped, L"64 MB", errors_text(1), true).empty());
    CHECK(!selftest_failure(kStopped, L"64 MB", L"0", false).empty());
}

// A long path is broken after separators so that all of it shows; nothing of it is lost.
TEST_CASE("gui_model.wrap_path") {
    using namespace ddr5::gui;
    const auto upTo = [](std::size_t n) {
        return [n](std::wstring_view s) {
            return s.size() <= n;
        };
    };
    CHECK((wrap_path(L"", upTo(10)) == L""));
    CHECK((wrap_path(L"C:\\a\\b.log", upTo(20)) == L"C:\\a\\b.log"));
    CHECK((wrap_path(L"C:\\users\\somebody\\b.log", upTo(12)) == L"C:\\users\\\nsomebody\\\nb.log"));
    CHECK((wrap_path(L"/tmp/dir/file", upTo(9)) == L"/tmp/dir/\nfile"));
    CHECK((wrap_path(L"abcdefgh", upTo(3)) == L"abc\ndef\ngh"));
    CHECK((wrap_path(L"ab", upTo(0)) == L"a\nb")); // nothing fits: still ends
}
