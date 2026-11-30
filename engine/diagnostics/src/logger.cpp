#include "aether/diagnostics/logger.hpp"
#include "aether/diagnostics/capability_report.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <ctime>
#include <iomanip>
#include <iostream>
#include <sstream>
#include <thread>

namespace aether::diagnostics {

namespace {
std::atomic<Logger*> g_default_logger{nullptr};

std::string lower_ascii(std::string_view sv) {
    std::string out(sv);
    for (char& ch : out) {
        if (ch >= 'A' && ch <= 'Z') {
            ch = static_cast<char>(ch - 'A' + 'a');
        }
    }
    return out;
}

std::string format_timestamp_utc() {
    const auto now = std::chrono::system_clock::now();
    const auto secs = std::chrono::time_point_cast<std::chrono::seconds>(now);
    const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(now - secs).count();
    const std::time_t tt = std::chrono::system_clock::to_time_t(secs);
    std::tm tm_val{};
#if defined(_WIN32)
    gmtime_s(&tm_val, &tt);
#else
    gmtime_r(&tt, &tm_val);
#endif
    char buf[64]{};
    std::snprintf(buf, sizeof(buf), "%04d-%02d-%02dT%02d:%02d:%02d.%03lldZ",
                  tm_val.tm_year + 1900,
                  tm_val.tm_mon + 1,
                  tm_val.tm_mday,
                  tm_val.tm_hour,
                  tm_val.tm_min,
                  tm_val.tm_sec,
                  static_cast<long long>(ms));
    return std::string(buf);
}

std::string format_thread_id() {
    std::ostringstream oss;
    oss << std::this_thread::get_id();
    return oss.str();
}
} // namespace

LogLevel parse_log_level(std::string_view text, bool* ok) noexcept {
    const std::string lower = lower_ascii(text);
    if (ok) *ok = true;
    if (lower == "trace") return LogLevel::Trace;
    if (lower == "debug") return LogLevel::Debug;
    if (lower == "info") return LogLevel::Info;
    if (lower == "warn" || lower == "warning") return LogLevel::Warn;
    if (lower == "error") return LogLevel::Error;
    if (lower == "critical" || lower == "fatal") return LogLevel::Critical;
    if (lower == "off" || lower == "none") return LogLevel::Off;
    if (ok) *ok = false;
    return LogLevel::Info;
}

void set_default_logger(Logger* logger) noexcept {
    g_default_logger.store(logger, std::memory_order_release);
}

Logger* default_logger() noexcept {
    return g_default_logger.load(std::memory_order_acquire);
}

Logger::~Logger() {
    shutdown();
}

void Logger::configure(const LoggerConfig& config) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (file_stream_.is_open()) {
        file_stream_.flush();
        file_stream_.close();
    }
    config_ = config;
    if (config_.max_file_size_bytes < 1024) {
        config_.max_file_size_bytes = 1024;
    }
    if (config_.max_files == 0) {
        config_.max_files = 1;
    }
    min_level_.store(config_.level, std::memory_order_relaxed);
    current_file_bytes_ = 0;

    if (config_.file_output) {
        open_log_file_locked();
    }
}

void Logger::shutdown() {
    std::lock_guard<std::mutex> lock(mutex_);
    if (file_stream_.is_open()) {
        file_stream_.flush();
        file_stream_.close();
    }
}

void Logger::open_log_file_locked() {
    std::error_code ec;
    std::filesystem::create_directories(config_.directory, ec);
    if (ec) {
        return;
    }
    active_file_path_ = config_.directory / (config_.file_prefix + ".log");
    file_stream_.open(active_file_path_, std::ios::out | std::ios::trunc);
    current_file_bytes_ = 0;
}

void Logger::rotate_if_needed_locked(std::size_t incoming_bytes) {
    if (!config_.file_output || !file_stream_.is_open()) {
        return;
    }
    if (current_file_bytes_ + incoming_bytes <= config_.max_file_size_bytes) {
        return;
    }

    file_stream_.flush();
    file_stream_.close();

    std::error_code ec;
    for (std::uint32_t i = config_.max_files; i > 1; --i) {
        const auto src = (i == 2)
            ? active_file_path_
            : (config_.directory / (config_.file_prefix + "." + std::to_string(i - 1) + ".log"));
        const auto dst = config_.directory / (config_.file_prefix + "." + std::to_string(i) + ".log");
        if (std::filesystem::exists(src, ec)) {
            std::filesystem::rename(src, dst, ec);
        }
    }
    if (config_.max_files == 1) {
        std::filesystem::remove(active_file_path_, ec);
    }

    open_log_file_locked();
}

void Logger::log(LogLevel lvl, std::string_view module, std::string_view message) {
    if (!should_log(lvl)) {
        return;
    }

    std::ostringstream oss;
    oss << "[" << format_timestamp_utc() << "]"
        << " [" << to_string(lvl) << "]"
        << " [T:" << format_thread_id() << "]"
        << " [" << module << "] "
        << message << '\n';
    const std::string line = oss.str();

    std::lock_guard<std::mutex> lock(mutex_);
    message_count_.fetch_add(1, std::memory_order_relaxed);

    if (config_.console_output) {
        auto& stream = (static_cast<std::uint8_t>(lvl) >= static_cast<std::uint8_t>(LogLevel::Error))
            ? std::cerr
            : std::cout;
        stream << line;
        if (static_cast<std::uint8_t>(lvl) >= static_cast<std::uint8_t>(LogLevel::Error)) {
            stream.flush();
        }
    }

    if (config_.file_output) {
        rotate_if_needed_locked(line.size());
        if (file_stream_.is_open()) {
            file_stream_.write(line.data(), static_cast<std::streamsize>(line.size()));
            current_file_bytes_ += line.size();
            if (static_cast<std::uint8_t>(lvl) >= static_cast<std::uint8_t>(LogLevel::Error)) {
                file_stream_.flush();
            }
        }
    }
}

void Logger::flush() {
    std::lock_guard<std::mutex> lock(mutex_);
    if (config_.console_output) {
        std::cout.flush();
        std::cerr.flush();
    }
    if (file_stream_.is_open()) {
        file_stream_.flush();
    }
}

std::filesystem::path Logger::active_log_file() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return active_file_path_;
}

std::string format_capability_report(const SystemCapabilityData& data) {
    std::ostringstream os;
    os << "=== AETHER Startup Capability Report ===\n"
       << "Engine Version     : " << data.engine_version << "\n"
       << "Operating System   : " << data.os_name << "\n"
       << "CPU                : " << data.cpu_name << "\n"
       << "Logical Threads    : " << data.logical_threads << "\n"
       << "System Memory      : " << data.available_ram_mib << " MiB available / "
       << data.total_ram_mib << " MiB total\n"
       << "GPU Device         : " << data.gpu_name << "\n"
       << "GPU Driver         : " << (data.gpu_driver.empty() ? "N/A" : data.gpu_driver) << "\n"
       << "Vulkan API Version : " << (data.vulkan_api_version.empty() ? "N/A" : data.vulkan_api_version) << "\n";

    if (!data.queue_capabilities.empty()) {
        os << "Queue Capabilities :\n";
        for (const auto& q : data.queue_capabilities) {
            os << "  - " << q << "\n";
        }
    }
    if (!data.optional_technologies.empty()) {
        os << "Optional Graphics Tech:\n";
        for (const auto& t : data.optional_technologies) {
            os << "  - " << t << "\n";
        }
    }
    if (!data.enabled_extensions.empty()) {
        os << "Enabled Extensions : " << data.enabled_extensions.size() << "\n";
        for (const auto& ext : data.enabled_extensions) {
            os << "  - " << ext << "\n";
        }
    }
    if (!data.enabled_features.empty()) {
        os << "Enabled Features   :\n";
        for (const auto& feat : data.enabled_features) {
            os << "  - " << feat << "\n";
        }
    }
    if (!data.active_config_summary.empty()) {
        os << "Active Config      : " << data.active_config_summary << "\n";
    }
    os << "========================================";
    return os.str();
}

} // namespace aether::diagnostics
