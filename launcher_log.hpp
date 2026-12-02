#pragma once
// The launchers' own log (nfsu2_launcher.log, nfsu2_launcher64.log): a line per event with the local time, rotated at start when it is larger
// than max_kb (name.1 .. name.<keep>). Moved from launcher.cpp unchanged.
#include <chrono>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <mutex>
#include <sstream>
#include <string>

namespace nfsu2raw::launcher_log {
namespace fs = std::filesystem;

class Log {
public:
    void open(const fs::path& directory, const std::string& name, unsigned max_kb, unsigned keep) {
        std::error_code ignore;
        fs::create_directories(directory, ignore);
        path_ = directory / name;
        rotate(max_kb, keep);
        file_.open(path_, std::ios::app);
    }
    void line(const std::string& level, const std::string& text) {
        std::lock_guard lock(mutex_);
        std::ostringstream stamp;
        const auto now = std::chrono::system_clock::now();
        const std::time_t t = std::chrono::system_clock::to_time_t(now);
        std::tm tm{};
#ifdef _WIN32
        localtime_s(&tm, &t);
#else
        localtime_r(&t, &tm);
#endif
        stamp << std::put_time(&tm, "%Y-%m-%d %H:%M:%S") << ' ' << level << ' ' << text;
        if (file_) file_ << stamp.str() << '\n' << std::flush;
        if (echo_) std::cerr << level << ' ' << text << std::endl;
    }
    void info(const std::string& text) { line("INFO ", text); }
    void warn(const std::string& text) { line("WARN ", text); }
    void error(const std::string& text) { line("ERROR", text); }
    void echo(bool on) { echo_ = on; }
    const fs::path& path() const { return path_; }

private:
    void rotate(unsigned max_kb, unsigned keep) {
        std::error_code ec;
        if (!fs::exists(path_, ec) || fs::file_size(path_, ec) <= uintmax_t(max_kb) * 1024) return;
        if (keep == 0) {
            fs::remove(path_, ec);
            return;
        }
        for (unsigned i = keep; i > 1; --i) {
            const fs::path from = path_.string() + "." + std::to_string(i - 1), to = path_.string() + "." + std::to_string(i);
            if (fs::exists(from, ec)) {
                fs::remove(to, ec);
                fs::rename(from, to, ec);
            }
        }
        fs::remove(path_.string() + ".1", ec);
        fs::rename(path_, path_.string() + ".1", ec);
    }
    fs::path path_;
    std::ofstream file_;
    std::mutex mutex_;
    bool echo_ = false;
};

}  // namespace nfsu2raw::launcher_log
