#pragma once

#include <atomic>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <string>
#include <string_view>
#include <vector>

namespace aether::diagnostics {

enum class LogLevel : std::uint8_t {
    Trace = 0,
    Debug = 1,
    Info = 2,
    Warn = 3,
    Error = 4,
    Critical = 5,
    Off = 6
};

[[nodiscard]] constexpr std::string_view to_string(LogLevel level) noexcept {
    switch (level) {
        case LogLevel::Trace: return "TRACE";
        case LogLevel::Debug: return "DEBUG";
        case LogLevel::Info: return "INFO";
        case LogLevel::Warn: return "WARN";
        case LogLevel::Error: return "ERROR";
        case LogLevel::Critical: return "CRITICAL";
        case LogLevel::Off: return "OFF";
    }
    return "UNKNOWN";
}

[[nodiscard]] LogLevel parse_log_level(std::string_view text, bool* ok = nullptr) noexcept;

struct LoggerConfig {
    LogLevel level{LogLevel::Info};
    bool console_output{true};
    bool file_output{false};
    std::filesystem::path directory{"logs"};
    std::string file_prefix{"aether"};
    std::size_t max_file_size_bytes{16ULL * 1024ULL * 1024ULL};
    std::uint32_t max_files{3};
};

class Logger {
public:
    Logger() = default;
    ~Logger();

    Logger(const Logger&) = delete;
    Logger& operator=(const Logger&) = delete;

    void configure(const LoggerConfig& config);
    void shutdown();

    void set_level(LogLevel level) noexcept {
        min_level_.store(level, std::memory_order_relaxed);
    }

    [[nodiscard]] LogLevel level() const noexcept {
        return min_level_.load(std::memory_order_relaxed);
    }

    [[nodiscard]] bool should_log(LogLevel lvl) const noexcept {
        return static_cast<std::uint8_t>(lvl) >= static_cast<std::uint8_t>(level());
    }

    void log(LogLevel lvl, std::string_view module, std::string_view message);
    void flush();

    [[nodiscard]] std::uint64_t total_messages() const noexcept {
        return message_count_.load(std::memory_order_relaxed);
    }

    [[nodiscard]] std::filesystem::path active_log_file() const;

private:
    void open_log_file_locked();
    void rotate_if_needed_locked(std::size_t incoming_bytes);

    std::atomic<LogLevel> min_level_{LogLevel::Info};
    std::atomic<std::uint64_t> message_count_{0};
    mutable std::mutex mutex_;
    LoggerConfig config_{};
    std::ofstream file_stream_;
    std::filesystem::path active_file_path_;
    std::size_t current_file_bytes_{0};
};

// Optional process-wide default logger pointer (not a hidden singleton owning subsystems;
// set explicitly by Application / tests when convenience macros are used).
void set_default_logger(Logger* logger) noexcept;
[[nodiscard]] Logger* default_logger() noexcept;

} // namespace aether::diagnostics

#define AETHER_LOG(logger_ptr, lvl, mod, msg_expr)                                          \
    do {                                                                                    \
        if (auto* _aether_log = (logger_ptr); _aether_log && _aether_log->should_log(lvl)) { \
            _aether_log->log((lvl), (mod), (msg_expr));                                     \
        }                                                                                   \
    } while (false)

#define AETHER_LOG_TRACE(mod, msg_expr)    AETHER_LOG(::aether::diagnostics::default_logger(), ::aether::diagnostics::LogLevel::Trace, (mod), (msg_expr))
#define AETHER_LOG_DEBUG(mod, msg_expr)    AETHER_LOG(::aether::diagnostics::default_logger(), ::aether::diagnostics::LogLevel::Debug, (mod), (msg_expr))
#define AETHER_LOG_INFO(mod, msg_expr)     AETHER_LOG(::aether::diagnostics::default_logger(), ::aether::diagnostics::LogLevel::Info, (mod), (msg_expr))
#define AETHER_LOG_WARN(mod, msg_expr)     AETHER_LOG(::aether::diagnostics::default_logger(), ::aether::diagnostics::LogLevel::Warn, (mod), (msg_expr))
#define AETHER_LOG_ERROR(mod, msg_expr)    AETHER_LOG(::aether::diagnostics::default_logger(), ::aether::diagnostics::LogLevel::Error, (mod), (msg_expr))
#define AETHER_LOG_CRITICAL(mod, msg_expr) AETHER_LOG(::aether::diagnostics::default_logger(), ::aether::diagnostics::LogLevel::Critical, (mod), (msg_expr))
