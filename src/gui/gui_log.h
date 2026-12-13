#pragma once
// gui_log.h - the GUI's log file. No Win32 calls, so it compiles (and is unit tested) on every platform; the window
// works out the two folders (gui_window.cpp) and passes them in.
#include <atomic>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <string>

namespace ddr5::gui {

// Where the log of a run went: the usual place (%LOCALAPPDATA%\ddr5ramtest), the temp folder, or nowhere.
enum class LogPlace { Normal, Temp, None };

// Where the log is written: `primary` first, `fallback` when that cannot be opened (either may be empty).
struct LogPaths {
    std::filesystem::path primary;
    std::filesystem::path fallback;
};

// The two paths from the folders Windows gives: `<localAppData>\ddr5ramtest\ddr5ramtest.log`, and
// `<tempDir>\ddr5ramtest.log` as the fallback (the usual folder may be read-only or missing). An empty folder gives an
// empty path, which open() skips.
LogPaths make_log_paths(const std::filesystem::path& localAppData, const std::filesystem::path& tempDir);

// The log file of one run at a time. open() is for the UI thread while no run is writing; write() is for any thread
// (the engine writes from its worker threads) and takes this class's own lock, so a block is never cut by another one.
class LogWriter {
  public:
    // Closes a log that is still open, creates the folder of `paths.primary` when it is missing, and opens the file for
    // appending, in text mode (UTF-8; Windows line ends there). When that does not work the fallback is tried. Never
    // throws.
    LogPlace open(const LogPaths& paths);

    // Appends `text` and flushes it, so one call is one block that a crash cannot lose half of: the engine's
    // text arrives as whole blocks (one error report, one message). False when there is no log open or the write
    // failed; a failure also sets failed() and stays set until the next open(). A later block is tried again.
    bool write(const std::string& text);

    void close();
    // Like close() but gives up at once when another thread is writing (force quit): false then.
    bool try_close();

    bool is_open() const;
    bool failed() const { return failed_.load(); }
    // Of the last open(): the file that was opened (empty when none) and which choice it was. They change only in
    // open(), so the UI thread reads them without taking the lock (it must never wait for the disk).
    LogPlace place() const { return place_; }
    const std::filesystem::path& path() const { return path_; }

  private:
    bool try_open(const std::filesystem::path& p, bool makeFolder);

    mutable std::mutex mu_; // guards f_
    std::ofstream f_;
    std::atomic<bool> failed_{false};
    LogPlace place_ = LogPlace::None;
    std::filesystem::path path_;
};

} // namespace ddr5::gui
