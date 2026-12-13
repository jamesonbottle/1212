#pragma once
// gui_run.h - starts and stops the engine for the GUI. Owns the Run, the worker thread and the log file.
// No Win32 calls: the window passes in the log paths and a callback for "the run is done", so this compiles (and is
// checked by CI) on every platform.
#include <atomic>
#include <chrono>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include "gui/gui_log.h"
#include "gui/gui_model.h"
#include "engine/log.h"
#include "engine/run.h"
#include "engine/suite.h"

namespace ddr5::gui {

// What the worker hands to the UI thread when run_suite() has returned.
struct RunDone {
    int exitCode = 3;        // run_suite()'s (suite.h); 3 = internal error
    std::string lastMessage; // the last line the engine wrote: the reason shown when a run could not start
};

class GuiRun {
  public:
    // Called on the worker thread when run_suite() has returned; it must only post a message. It takes the result and
    // returns true, or returns false and leaves it: the result then waits for take_undelivered().
    using DoneFn = std::function<bool(std::unique_ptr<RunDone>&)>;

    GuiRun() = default;
    ~GuiRun(); // stops and joins the worker: the Run must outlive it
    GuiRun(const GuiRun&) = delete;
    GuiRun& operator=(const GuiRun&) = delete;

    // Opens the log, creates the Run and starts the worker. On failure (the Run's memory, the OS refusing a new
    // thread) nothing is running, the log is closed and `why` says what failed.
    bool start(const Settings& s, const LogPaths& paths, DoneFn onDone, std::string& why);

    bool busy() const { return busy_.load(); }
    bool has_run() const { return run_ != nullptr; }

    // Asks the run to stop (no-op when none is going). The worker still has to report its end.
    void request_stop();

    // The engine's text of the current or last run (the newest kOutputLimit bytes, whole lines) and a counter that
    // changes whenever it does, so the window copies the text only when there is something new.
    static constexpr size_t kOutputLimit = 64 * 1024;
    std::string output() const;
    u64 output_version() const { return outputVersion_.load(); }

    // Waits at most `limit` for run_suite() to return; false if it has not. Only for the end of the Windows session,
    // where the process may be ended as soon as the window has answered: everywhere else the UI never waits.
    bool wait_ended(std::chrono::milliseconds limit) const;

    // Adds a line of the front-end's own to the log and the output text. It takes the file lock and writes to the disk,
    // so it waits if an engine thread is writing: the UI thread calls it only for rare events (the
    // end of the Windows session, sleep).
    void note(const std::string& line) { write_log(line + "\n"); }

    // UI thread, after the run reported its end: joins the worker and closes the log.
    void finish();

    // The result of a run whose DoneFn could not deliver it (a full message queue), once; else null.
    std::unique_ptr<RunDone> take_undelivered();

    // Closes the log if it is open (window destroyed).
    void close_log();
    // The same without waiting: false when the log is busy (force quit: another thread is writing it).
    bool try_close_log();

    // Follow the run. status() needs has_run().
    Run::Status status() const { return run_->status(); }
    u64 error_count() const { return run_ ? run_->error_count() : 0; }
    // The log of the current or last run: a write failed (disk full...), which choice of folder was opened (None: no
    // log), and the file itself (empty when none). They change only in start(), on the UI thread.
    bool log_failed() const { return log_.failed(); }
    LogPlace log_place() const { return log_.place(); }
    const std::filesystem::path& log_path() const { return log_.path(); }

  private:
    void open_log(const LogPaths& paths, const Settings& s);
    void write_log(const std::string& text);
    void append_output(const std::string& text); // outMu_ must be held

    Logger logger_; // declared before run_, so it outlives it
    std::unique_ptr<Run> run_;
    std::thread worker_;
    std::atomic<bool> busy_{false};
    std::atomic<bool> ended_{true}; // run_suite() of the current run has returned

    // Two locks of this class, so that the UI never waits for the disk: orderMu_ is held while a block goes to the file
    // and to the output text (so both have the same order), outMu_ only while text is copied in or out. The engine
    // writes from its worker threads. Order: orderMu_, then outMu_. The file has a lock of its own inside LogWriter.
    std::mutex orderMu_;
    LogWriter log_;
    mutable std::mutex outMu_; // guards lastLine_, output_ and undelivered_
    std::string lastLine_;
    std::string output_;
    std::unique_ptr<RunDone> undelivered_;
    std::atomic<u64> outputVersion_{0};
};

} // namespace ddr5::gui
