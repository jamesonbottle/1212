// gui_log.cpp - see gui_log.h. No Win32 calls in this file.
#include "gui/gui_log.h"
#include <system_error>
#include "gui/gui_text.h"

namespace ddr5::gui {

LogPaths make_log_paths(const std::filesystem::path& localAppData, const std::filesystem::path& tempDir) {
    LogPaths p;
    if (!localAppData.empty())
        p.primary = localAppData / kLogFolderName / kLogFileName;
    if (!tempDir.empty())
        p.fallback = tempDir / kLogFileName;
    return p;
}

// mu_ must be held.
bool LogWriter::try_open(const std::filesystem::path& p, bool makeFolder) {
    if (p.empty())
        return false;
    if (makeFolder && p.has_parent_path()) {
        std::error_code ec; // a folder that could not be made shows as the failed open below
        std::filesystem::create_directories(p.parent_path(), ec);
    }
    f_.clear();
    f_.open(p, std::ios::app);
    if (f_.is_open())
        return true;
    f_.clear();
    return false;
}

LogPlace LogWriter::open(const LogPaths& paths) {
    std::lock_guard<std::mutex> l(mu_);
    try {
        if (f_.is_open())
            f_.close();
        f_.clear();
        failed_ = false;
        path_.clear();
        place_ = LogPlace::None;
        if (try_open(paths.primary, true)) {
            place_ = LogPlace::Normal;
            path_ = paths.primary;
        } else if (try_open(paths.fallback, false)) {
            place_ = LogPlace::Temp;
            path_ = paths.fallback;
        }
    } catch (...) { // no memory for a path: no log, and the run goes on without it
        f_.close();
        path_.clear();
        place_ = LogPlace::None;
    }
    return place_;
}

bool LogWriter::write(const std::string& text) {
    std::lock_guard<std::mutex> l(mu_);
    if (!f_.is_open())
        return false;
    f_.write(text.data(), static_cast<std::streamsize>(text.size()));
    f_.flush(); // one call is one block: it is on its way to the disk before the engine goes on
    if (!f_) {
        failed_ = true;
        f_.clear(); // a later block may fit (space freed): it is tried, and the log stays marked as incomplete
        return false;
    }
    return true;
}

void LogWriter::close() {
    std::lock_guard<std::mutex> l(mu_);
    if (f_.is_open())
        f_.close();
}

bool LogWriter::try_close() {
    if (!mu_.try_lock())
        return false;
    if (f_.is_open())
        f_.close();
    mu_.unlock();
    return true;
}

bool LogWriter::is_open() const {
    std::lock_guard<std::mutex> l(mu_);
    return f_.is_open();
}

} // namespace ddr5::gui
