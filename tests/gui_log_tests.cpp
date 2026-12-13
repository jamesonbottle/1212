// gui_log_tests.cpp - unit tests for the gui log module (gui_log.h): the log file of the GUI.
#include "test_harness.h"
#include <filesystem>
#include <fstream>
#include <iterator>
#include <sstream>
#include <thread>
#include <vector>
#include "gui/gui_log.h"

namespace {

namespace fs = std::filesystem;

// A folder of its own for one test case, empty at the start and removed at the end.
struct TestDir {
    fs::path dir;
    explicit TestDir(const char* name) : dir(fs::temp_directory_path() / (std::string("ddr5_gui_log_") + name)) {
        std::error_code ec;
        fs::remove_all(dir, ec);
        fs::create_directories(dir, ec);
    }
    ~TestDir() {
        std::error_code ec;
        fs::remove_all(dir, ec);
    }
};

// Read in text mode, as the log is written: on Windows each "\n" is "\r\n" in the file.
std::string read_all(const fs::path& p) {
    std::ifstream in(p);
    return std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
}

} // namespace

// The two paths: the usual folder is a folder of its own under %LOCALAPPDATA%, the fallback is the temp folder itself.
TEST_CASE("gui_log.make_log_paths") {
    using namespace ddr5::gui;
    const fs::path appdata = fs::path("appdata");
    const fs::path temp = fs::path("temp");
    const LogPaths p = make_log_paths(appdata, temp);
    CHECK(p.primary == appdata / "ddr5ramtest" / "ddr5ramtest.log");
    CHECK(p.fallback == temp / "ddr5ramtest.log");
    // a folder that Windows did not give leaves its path empty, which open() skips
    CHECK(make_log_paths({}, temp).primary.empty());
    CHECK(make_log_paths({}, temp).fallback == temp / "ddr5ramtest.log");
    CHECK(make_log_paths(appdata, {}).fallback.empty());
}

// The folder is made when it is missing, and a second open() appends to what is there.
TEST_CASE("gui_log.open_makes_folder_and_appends") {
    using namespace ddr5::gui;
    const TestDir t("append");
    const fs::path file = t.dir / "new" / "deeper" / "ddr5ramtest.log";
    LogWriter w;
    CHECK(!w.is_open());
    CHECK(w.place() == LogPlace::None);
    REQUIRE(w.open(LogPaths{file, {}}) == LogPlace::Normal);
    CHECK(w.is_open());
    CHECK(w.path() == file);
    CHECK(w.write("first\n"));
    CHECK(read_all(file) == "first\n"); // flushed by the write itself, the file is not closed yet
    w.close();
    CHECK(!w.is_open());
    CHECK(!w.write("lost\n")); // no log open: nothing written, and it is not a "failed write"
    CHECK(!w.failed());
    REQUIRE(w.open(LogPaths{file, {}}) == LogPlace::Normal);
    CHECK(w.write("second\n"));
    w.close();
    CHECK(read_all(file) == "first\nsecond\n");
}

// A primary that cannot be opened (its folder cannot be made: a file is in the way) gives the fallback; with neither
// there is no log, and the writer says so without failing.
TEST_CASE("gui_log.fallback_and_none") {
    using namespace ddr5::gui;
    const TestDir t("fallback");
    const fs::path blocker = t.dir / "blocker";
    { std::ofstream(blocker) << "a file, not a folder"; }
    const fs::path primary = blocker / "sub" / "ddr5ramtest.log";
    const fs::path fallback = t.dir / "fallback.log";
    LogWriter w;
    REQUIRE(w.open(LogPaths{primary, fallback}) == LogPlace::Temp);
    CHECK(w.path() == fallback);
    CHECK(w.write("in the fallback\n"));
    w.close();
    CHECK(read_all(fallback) == "in the fallback\n");

    // an empty primary (no %LOCALAPPDATA%) goes straight to the fallback
    CHECK(w.open(LogPaths{{}, fallback}) == LogPlace::Temp);

    CHECK(w.open(LogPaths{primary, blocker / "also.log"}) == LogPlace::None);
    CHECK(!w.is_open());
    CHECK(w.path().empty());
    CHECK(!w.write("nowhere\n"));
    CHECK(!w.failed());
    CHECK(w.open(LogPaths{}) == LogPlace::None);
}

#ifndef _WIN32
// A disk that is full: /dev/full opens and then refuses every write. The failure is reported, remembered until the
// next open, and later blocks are tried again.
TEST_CASE("gui_log.write_failure") {
    using namespace ddr5::gui;
    if (!fs::exists("/dev/full"))
        return;
    LogWriter w;
    REQUIRE(w.open(LogPaths{"/dev/full", {}}) == LogPlace::Normal);
    CHECK(!w.failed());
    CHECK(!w.write("block\n"));
    CHECK(w.failed());
    CHECK(!w.write("another block\n")); // tried again, still full
    CHECK(w.failed());
    CHECK(w.is_open());
    const TestDir t("full");
    REQUIRE(w.open(LogPaths{t.dir / "ok.log", {}}) == LogPlace::Normal);
    CHECK(!w.failed()); // a new open starts clean
    CHECK(w.write("fine\n"));
}
#endif

// Several threads write whole blocks at once (the engine does): no block is cut by another one, and none is lost.
TEST_CASE("gui_log.threads_write_whole_blocks") {
    using namespace ddr5::gui;
    const TestDir t("threads");
    const fs::path file = t.dir / "ddr5ramtest.log";
    LogWriter w;
    REQUIRE(w.open(LogPaths{file, {}}) == LogPlace::Normal);
    constexpr int kThreads = 4, kBlocks = 200;
    std::vector<std::thread> pool;
    for (int id = 0; id < kThreads; ++id)
        pool.emplace_back([&w, id] {
            for (int n = 0; n < kBlocks; ++n) {
                const std::string tag = std::to_string(id) + "-" + std::to_string(n);
                w.write("block " + tag + " start\n    block " + tag + " end\n");
            }
        });
    for (std::thread& th : pool)
        th.join();
    CHECK(!w.failed());
    CHECK(w.try_close()); // nobody is writing now
    CHECK(!w.is_open());
    std::istringstream in(read_all(file));
    std::string first, second;
    int blocks = 0;
    while (std::getline(in, first) && std::getline(in, second)) {
        // between "block " and " start"; a line too short for that is a cut block, and fails the check below
        const std::string tag = first.size() > 12 ? first.substr(6, first.size() - 12) : std::string();
        CHECK_MESSAGE((first == "block " + tag + " start" && second == "    block " + tag + " end"),
                      "cut block: '" << first << "' / '" << second << "'");
        ++blocks;
    }
    CHECK(blocks == kThreads * kBlocks);
}
