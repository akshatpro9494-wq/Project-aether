#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <utility>
#include <variant>

namespace aether::core {

enum class ErrorCode : std::uint32_t {
    None = 0,
    InvalidArgument,
    InvalidConfig,
    FileNotFound,
    IoError,
    InitializationFailed,
    PlatformError,
    UnsupportedHardware,
    VulkanError,
    ValidationError,
    ShaderCompilationFailed,
    RenderGraphInvalid,
    ResourceInvalid,
    OutOfMemory,
    Timeout,
    InternalError
};

[[nodiscard]] constexpr std::string_view to_string(ErrorCode code) noexcept {
    switch (code) {
        case ErrorCode::None: return "None";
        case ErrorCode::InvalidArgument: return "InvalidArgument";
        case ErrorCode::InvalidConfig: return "InvalidConfig";
        case ErrorCode::FileNotFound: return "FileNotFound";
        case ErrorCode::IoError: return "IoError";
        case ErrorCode::InitializationFailed: return "InitializationFailed";
        case ErrorCode::PlatformError: return "PlatformError";
        case ErrorCode::UnsupportedHardware: return "UnsupportedHardware";
        case ErrorCode::VulkanError: return "VulkanError";
        case ErrorCode::ValidationError: return "ValidationError";
        case ErrorCode::ShaderCompilationFailed: return "ShaderCompilationFailed";
        case ErrorCode::RenderGraphInvalid: return "RenderGraphInvalid";
        case ErrorCode::ResourceInvalid: return "ResourceInvalid";
        case ErrorCode::OutOfMemory: return "OutOfMemory";
        case ErrorCode::Timeout: return "Timeout";
        case ErrorCode::InternalError: return "InternalError";
    }
    return "Unknown";
}

struct Error {
    ErrorCode code{ErrorCode::InternalError};
    std::string message;
    std::string context;

    [[nodiscard]] std::string format() const {
        std::string out{"["};
        out += to_string(code);
        out += "] ";
        out += message;
        if (!context.empty()) {
            out += " (context: ";
            out += context;
            out += ")";
        }
        return out;
    }
};

template <typename T>
class [[nodiscard]] Result {
public:
    Result(T value) : storage_(std::move(value)) {}
    Result(Error err) : storage_(std::move(err)) {}

    [[nodiscard]] static Result ok(T value) {
        return Result(std::move(value));
    }

    [[nodiscard]] static Result fail(ErrorCode code, std::string message, std::string context = {}) {
        return Result(Error{code, std::move(message), std::move(context)});
    }

    [[nodiscard]] bool has_value() const noexcept {
        return std::holds_alternative<T>(storage_);
    }

    [[nodiscard]] explicit operator bool() const noexcept {
        return has_value();
    }

    [[nodiscard]] T& value() & { return std::get<T>(storage_); }
    [[nodiscard]] const T& value() const& { return std::get<T>(storage_); }
    [[nodiscard]] T&& value() && { return std::get<T>(std::move(storage_)); }

    [[nodiscard]] const Error& error() const& { return std::get<Error>(storage_); }
    [[nodiscard]] Error&& error() && { return std::get<Error>(std::move(storage_)); }

private:
    std::variant<T, Error> storage_;
};

template <>
class [[nodiscard]] Result<void> {
public:
    Result() : has_error_(false) {}
    Result(Error err) : has_error_(true), error_(std::move(err)) {}

    [[nodiscard]] static Result ok() { return Result(); }

    [[nodiscard]] static Result fail(ErrorCode code, std::string message, std::string context = {}) {
        return Result(Error{code, std::move(message), std::move(context)});
    }

    [[nodiscard]] bool has_value() const noexcept { return !has_error_; }
    [[nodiscard]] explicit operator bool() const noexcept { return has_value(); }

    [[nodiscard]] const Error& error() const& { return error_; }
    [[nodiscard]] Error&& error() && { return std::move(error_); }

private:
    bool has_error_{false};
    Error error_{};
};

} // namespace aether::core
