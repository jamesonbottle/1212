// gui_run_tests.cpp - unit tests for the gui run module.
#include "test_harness.h"
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <memory>
#include <thread>
#include "gui/gui_run.h"

namespace {

// Small enough that a hundred runs take a few seconds, and it starts on a machine that cannot lock memory.
Settings small_run() {
    Settings s;
    s.megabytes = 8;
    s.threads = 2;
    s.largePages = false;
    s.allowUnlocked = true;
    return s;
}

// How many runs the cycle test makes: 100, as point 8 of docs/gui-rewrite-plan.md asks. A run costs about a quarter of
// a second (the engine's monitor loop), so this takes about 25 s; DDR5_GUI_CYCLES=n overrides it (a few for a quick
// try).
int cycle_count() {
    const char* env = std::getenv("DDR5_GUI_CYCLES");
    const int n = env ? std::atoi(env) : 0;
    return n > 0 ? n : 100;
}

} // namespace

// The GUI's worker thread (gui_run.h): many runs one after another, each stopped at a different moment. Under
// AddressSanitizer this also shows that nothing is left behind, under ThreadSanitizer that nothing races.
TEST_CASE("gui_run.start_stop_cycles") {
    using namespace ddr5::gui;
    const LogPaths paths{std::filesystem::temp_directory_path() / "ddr5_gui_run_test.log", {}};
    {
        GuiRun run;
        const int cycles = cycle_count();
        for (int i = 0; i < cycles; i++) {
            std::unique_ptr<RunDone> got; // written by the worker, read after finish() has joined it
            std::string why;
            REQUIRE(run.start(
                small_run(), paths,
                [&got](std::unique_ptr<RunDone>& done) {
                    got = std::move(done);
                    return true;
                },
                why));
            CHECK(run.busy());
            std::this_thread::sleep_for(std::chrono::milliseconds(i % 7));
            static_cast<void>(run.output()); // the UI reads while the engine writes
            static_cast<void>(run.status());
            run.request_stop();
            REQUIRE(run.wait_ended(std::chrono::seconds(30)));
            run.finish();
            REQUIRE(got != nullptr);
            // stopped during the test, or during the allocation (which the engine reports as "could not start")
            CHECK_MESSAGE((got->exitCode == kExitIncomplete || got->exitCode == 2), "exit " << got->exitCode);
            CHECK(!got->lastMessage.empty());
            CHECK(!run.busy());
            CHECK(run.take_undelivered() == nullptr);
        }
    }
    std::filesystem::remove(paths.primary);
}

// A result that cannot be delivered is kept for the UI's timer; a run still going when the object dies is stopped.
TEST_CASE("gui_run.undelivered_and_destroy") {
    using namespace ddr5::gui;
    const LogPaths paths{std::filesystem::temp_directory_path() / "ddr5_gui_run_test2.log", {}};
    {
        GuiRun run;
        std::string why;
        const auto refuse = [](std::unique_ptr<RunDone>&) {
            return false;
        };
        REQUIRE(run.start(small_run(), paths, refuse, why));
        run.request_stop();
        run.finish();
        const std::unique_ptr<RunDone> lost = run.take_undelivered();
        REQUIRE(lost != nullptr);
        CHECK(run.take_undelivered() == nullptr);
        REQUIRE(run.start(small_run(), paths, refuse, why)); // left running: the destructor stops and joins it
    }
    std::filesystem::remove(paths.primary);
}
