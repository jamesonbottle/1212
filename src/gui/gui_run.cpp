// gui_run.cpp - see gui_run.h. No Win32 calls in this file.
#include "gui/gui_run.h"
#include <ctime>
#include <utility>
#include "build_version.h"
#include "gui/start_guard.h"

namespace ddr5::gui {

namespace {

// The first line of every run in the log.
std::string header_line(const Settings& s) {
    std::tm lt{};
    const std::time_t now = std::time(nullptr);
#if defined(_WIN32)
    localtime_s(&lt, &now);
#else
    localtime_r(&now, &lt);
#endif
    std::string h;
    appendf(h,
            "---- DDR5 RAM Test run %04d-%02d-%02d %02d:%02d:%02d  %llu MB, %d threads, cache=%d rng=%d set=%d fpu=%d "
            "stop-on-error=%d, version %s ----\n",
            lt.tm_year + 1900, lt.tm_mon + 1, lt.tm_mday, lt.tm_hour, lt.tm_min, lt.tm_sec,
            static_cast<unsigned long long>(s.megabytes), s.threads, static_cast<int>(s.cacheMode),
            static_cast<int>(s.rngMode), static_cast<int>(s.suite), static_cast<int>(s.stressFpu),
            static_cast<int>(s.stopOnError), DDR5_VERSION);
    return h;
}

} // namespace

GuiRun::~GuiRun() {
    request_stop(); // only matters if the window went away with a run still going
    if (worker_.joinable())
        worker_.join();
}

void GuiRun::open_log(const LogPaths& paths, const Settings& s) {
    std::lock_guard<std::mutex> l(logMu_);
    {
        std::lock_guard<std::mutex> o(outMu_);
        lastLine_.clear();
        output_.clear();
        undelivered_.reset();
        ++outputVersion_;
    }
    logFailed_ = false;
    logPlace_ = LogPlace::Exe;
    if (log_.is_open())
        log_.close();
    log_.clear();
    log_.open(paths.primary, std::ios::app);
    if (!log_.is_open()) {
        log_.clear();
        if (!paths.fallback.empty()) {
            log_.open(paths.fallback, std::ios::app);
            logPlace_ = LogPlace::Temp;
        }
        if (!log_.is_open()) {
            log_.clear();
            logPlace_ = LogPlace::None;
        }
    }
    const std::string header = header_line(s);
    {
        std::lock_guard<std::mutex> o(outMu_);
        append_output(header);
    }
    if (log_.is_open()) {
        log_ << header;
        log_.flush();
        if (!log_)
            logFailed_ = true;
    }
}

void GuiRun::append_output(const std::string& text) {
    output_ += text;
    if (output_.size() > kOutputLimit) { // drop the oldest lines
        const size_t cut = output_.find('\n', output_.size() - kOutputLimit);
        output_.erase(0, cut == std::string::npos ? output_.size() - kOutputLimit : cut + 1);
    }
    ++outputVersion_;
}

std::string GuiRun::output() const {
    std::lock_guard<std::mutex> o(outMu_);
    return output_;
}

// The Logger's sink: the engine calls it from its worker threads.
void GuiRun::write_log(const std::string& text) {
    std::lock_guard<std::mutex> l(logMu_); // held over both, so the file and the output box have the same order
    {
        std::lock_guard<std::mutex> o(outMu_);
        append_output(text);
        const size_t e = text.find_last_not_of("\r\n");
        if (e != std::string::npos) {
            size_t b = text.find_last_of('\n', e);
            b = b == std::string::npos ? 0 : b + 1;
            lastLine_ = text.substr(b, e - b + 1);
        }
    }
    if (log_.is_open()) {
        log_ << text;
        log_.flush();
        if (!log_)
            logFailed_ = true;
    }
}

std::unique_ptr<RunDone> GuiRun::take_undelivered() {
    std::lock_guard<std::mutex> o(outMu_);
    return std::move(undelivered_);
}

bool GuiRun::start(const Settings& s, const LogPaths& paths, DoneFn onDone, std::string& why) {
    why.clear();
    if (busy_.load()) {
        why = "a run is already active";
        return false;
    }
    if (worker_.joinable())
        worker_.join();
    open_log(paths, s);
    logger_.sink = [this](const std::string& text) {
        write_log(text);
    };
    ended_ = false;
    // Everything that can throw (the Run's memory, the OS refusing a new thread) happens here
    std::unique_ptr<Run> run;
    std::thread worker;
    if (!try_start(
            [&] {
                run = std::make_unique<Run>(logger_);
                Run* r = run.get();
                // made here, so that the worker has nothing to allocate to say that it is done
                auto result = std::make_unique<RunDone>();
                worker = std::thread([this, s, r, onDone, done = std::move(result)]() mutable {
                    // run_suite reports its own exceptions; this is for what gets past it, which would otherwise end
                    // the process without a word. The exit code stays 3 (internal error) then.
                    try {
                        done->exitCode = run_suite(s, *r);
                    } catch (const std::exception& e) {
                        try { // no memory for the text or the log failing must not end the process either
                            write_log(std::string("internal error: ") + e.what() + "\n");
                        } catch (...) {}
                    } catch (...) {
                        try {
                            write_log("internal error: unknown exception\n");
                        } catch (...) {}
                    }
                    try {
                        std::lock_guard<std::mutex> o(outMu_);
                        done->lastMessage = lastLine_;
                    } catch (...) {} // no memory for the text: the exit code still gets through
                    ended_ = true;
                    if (onDone && !onDone(done)) {
                        std::lock_guard<std::mutex> o(outMu_);
                        undelivered_ = std::move(done);
                    }
                });
            },
            why)) {
        std::lock_guard<std::mutex> l(logMu_);
        const std::string line = "run did not start: " + why + "\n";
        {
            std::lock_guard<std::mutex> o(outMu_);
            append_output(line);
        }
        if (log_.is_open()) {
            log_ << line; // best effort, the header line is already there
            log_.close();
        }
        ended_ = true;
        run_.reset(); // the values of an earlier run must not pass for this one's
        return false;
    }
    run_ = std::move(run);
    worker_ = std::move(worker);
    busy_ = true;
    return true;
}

void GuiRun::request_stop() {
    if (!busy_.load() || !run_)
        return;
    run_->stop = true;
}

bool GuiRun::wait_ended(std::chrono::milliseconds limit) const {
    const auto deadline = std::chrono::steady_clock::now() + limit;
    while (!ended_.load()) {
        if (std::chrono::steady_clock::now() >= deadline)
            return false;
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }
    return true;
}

void GuiRun::finish() {
    if (worker_.joinable())
        worker_.join();
    busy_ = false;
    close_log();
}

void GuiRun::close_log() {
    std::lock_guard<std::mutex> l(logMu_);
    if (log_.is_open())
        log_.close();
}

bool GuiRun::try_close_log() {
    if (!logMu_.try_lock())
        return false;
    if (log_.is_open())
        log_.close();
    logMu_.unlock();
    return true;
}

} // namespace ddr5::gui
