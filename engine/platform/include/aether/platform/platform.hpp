#pragma once

#include "aether/core/result.hpp"

#include <array>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <string>
#include <vector>

struct GLFWwindow;

namespace aether::platform {

struct SystemInfo {
    std::string os_name;
    std::string cpu_name;
    std::uint32_t logical_cpu_count{1};
    std::uint64_t total_ram_mib{0};
    std::uint64_t available_ram_mib{0};
};

[[nodiscard]] SystemInfo query_system_info();
[[nodiscard]] double high_res_time_seconds() noexcept;

namespace fs {
[[nodiscard]] core::Result<std::vector<std::uint8_t>> read_binary_file(const std::filesystem::path& path);
[[nodiscard]] core::Result<std::string> read_text_file(const std::filesystem::path& path);
[[nodiscard]] core::Result<void> write_binary_file(const std::filesystem::path& path,
                                                   const void* data,
                                                   std::size_t size);
} // namespace fs

enum class KeyCode : std::uint16_t {
    Unknown = 0,
    Escape,
    Space,
    Enter,
    Tab,
    W, A, S, D, Q, E, R, F, V,
    F1, F11,
    Up, Down, Left, Right,
    LeftShift, RightShift,
    Count
};

enum class MouseButton : std::uint8_t {
    Left = 0,
    Right = 1,
    Middle = 2,
    Count
};

struct WindowDesc {
    std::string title{"AETHER Sandbox"};
    std::uint32_t width{1280};
    std::uint32_t height{720};
    bool fullscreen{false};
    bool resizable{true};
};

struct WindowExtent {
    std::uint32_t logical_width{0};
    std::uint32_t logical_height{0};
    std::uint32_t framebuffer_width{0};
    std::uint32_t framebuffer_height{0};
    float content_scale_x{1.0f};
    float content_scale_y{1.0f};
};

class Window {
public:
    Window() = default;
    ~Window();

    Window(const Window&) = delete;
    Window& operator=(const Window&) = delete;

    [[nodiscard]] core::Result<void> initialize(const WindowDesc& desc);
    void shutdown() noexcept;

    void poll_events() noexcept;
    void wait_events_timeout(double seconds) noexcept;

    [[nodiscard]] bool should_close() const noexcept;
    void request_close() noexcept;

    [[nodiscard]] bool is_minimized() const noexcept;
    [[nodiscard]] bool is_focused() const noexcept { return focused_; }
    [[nodiscard]] bool is_fullscreen() const noexcept { return fullscreen_; }
    [[nodiscard]] bool consume_resized() noexcept;

    void set_fullscreen(bool fullscreen);
    void set_title(std::string_view title);
    void set_cursor_visible(bool visible);

    [[nodiscard]] WindowExtent extent() const noexcept;
    [[nodiscard]] bool is_key_down(KeyCode key) const noexcept;
    [[nodiscard]] bool was_key_pressed(KeyCode key) const noexcept;
    [[nodiscard]] bool is_mouse_down(MouseButton button) const noexcept;
    [[nodiscard]] std::pair<double, double> cursor_position() const noexcept { return {cursor_x_, cursor_y_}; }

    [[nodiscard]] std::vector<const char*> required_vulkan_instance_extensions() const;
    [[nodiscard]] GLFWwindow* native_handle() const noexcept { return window_; }

    void set_resize_callback(std::function<void(std::uint32_t, std::uint32_t)> cb) {
        on_resize_ = std::move(cb);
    }

private:
    static KeyCode map_glfw_key(int key) noexcept;

    GLFWwindow* window_{nullptr};
    bool glfw_initialized_{false};
    bool fullscreen_{false};
    bool focused_{true};
    bool resized_flag_{false};
    int windowed_x_{100};
    int windowed_y_{100};
    int windowed_w_{1280};
    int windowed_h_{720};
    double cursor_x_{0.0};
    double cursor_y_{0.0};
    std::array<bool, static_cast<std::size_t>(KeyCode::Count)> keys_down_{};
    std::array<bool, static_cast<std::size_t>(KeyCode::Count)> keys_pressed_{};
    std::array<bool, static_cast<std::size_t>(MouseButton::Count)> mouse_down_{};
    std::function<void(std::uint32_t, std::uint32_t)> on_resize_;
};

} // namespace aether::platform
