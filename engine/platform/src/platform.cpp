#include "aether/platform/platform.hpp"
#include "aether/diagnostics/logger.hpp"

#include <chrono>
#include <fstream>
#include <sstream>
#include <thread>

#if defined(_WIN32)
#include <windows.h>
#else
#include <sys/sysinfo.h>
#include <sys/utsname.h>
#endif

#if AETHER_HAS_GLFW
#define GLFW_INCLUDE_NONE
#include <GLFW/glfw3.h>
#endif

namespace aether::platform {

namespace {

#if AETHER_HAS_GLFW
void glfw_error_callback(int code, const char* description) {
    AETHER_LOG_ERROR("Platform",
                     "GLFW error (" + std::to_string(code) + "): " +
                         (description ? std::string(description) : "unknown"));
}
#endif

} // namespace

SystemInfo query_system_info() {
    SystemInfo info;
    info.logical_cpu_count = std::max(1U, std::thread::hardware_concurrency());

#if defined(_WIN32)
    info.os_name = "Windows";
    MEMORYSTATUSEX mem{};
    mem.dwLength = sizeof(mem);
    if (GlobalMemoryStatusEx(&mem)) {
        info.total_ram_mib = mem.ullTotalPhys / (1024ULL * 1024ULL);
        info.available_ram_mib = mem.ullAvailPhys / (1024ULL * 1024ULL);
    }
    info.cpu_name = "x86_64 CPU";
#else
    struct utsname uts{};
    if (uname(&uts) == 0) {
        info.os_name = std::string(uts.sysname) + " " + uts.release + " (" + uts.machine + ")";
    } else {
        info.os_name = "Linux";
    }

    struct sysinfo si{};
    if (sysinfo(&si) == 0) {
        const std::uint64_t unit = si.mem_unit > 0 ? si.mem_unit : 1ULL;
        info.total_ram_mib = (static_cast<std::uint64_t>(si.totalram) * unit) / (1024ULL * 1024ULL);
        info.available_ram_mib = (static_cast<std::uint64_t>(si.freeram) * unit) / (1024ULL * 1024ULL);
    }

    // Refine available RAM from /proc/meminfo MemAvailable when present
    if (std::ifstream meminfo("/proc/meminfo"); meminfo.is_open()) {
        std::string line;
        while (std::getline(meminfo, line)) {
            if (line.rfind("MemAvailable:", 0) == 0) {
                std::istringstream iss(line.substr(13));
                std::uint64_t kib = 0;
                if (iss >> kib) {
                    info.available_ram_mib = kib / 1024ULL;
                }
                break;
            }
        }
    }

    std::string vendor_id;
    std::string cpu_family;
    if (std::ifstream cpuinfo("/proc/cpuinfo"); cpuinfo.is_open()) {
        std::string line;
        while (std::getline(cpuinfo, line)) {
            auto extract_val = [&](std::string_view prefix) -> std::string {
                if (line.rfind(prefix, 0) != 0) return {};
                const auto colon = line.find(':');
                if (colon == std::string::npos) return {};
                std::string val = line.substr(colon + 1);
                const auto first = val.find_first_not_of(" \t");
                return (first != std::string::npos) ? val.substr(first) : std::string{};
            };
            if (vendor_id.empty()) vendor_id = extract_val("vendor_id");
            if (cpu_family.empty()) cpu_family = extract_val("cpu family");
            if (info.cpu_name.empty()) {
                std::string name = extract_val("model name");
                if (!name.empty() && name != "unknown") {
                    info.cpu_name = std::move(name);
                    break;
                }
            }
        }
    }
    if (info.cpu_name.empty()) {
        if (!vendor_id.empty()) {
            info.cpu_name = vendor_id + (!cpu_family.empty() ? (" (family " + cpu_family + ")") : "");
        } else {
            info.cpu_name = "Unknown CPU";
        }
    }
#endif

    return info;
}

double high_res_time_seconds() noexcept {
    static const auto t0 = std::chrono::steady_clock::now();
    return std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
}

namespace fs {

core::Result<std::vector<std::uint8_t>> read_binary_file(const std::filesystem::path& path) {
    std::ifstream file(path, std::ios::binary | std::ios::ate);
    if (!file.is_open()) {
        return core::Result<std::vector<std::uint8_t>>::fail(
            core::ErrorCode::FileNotFound,
            "Unable to open binary file: " + path.string());
    }
    const auto end_pos = file.tellg();
    if (end_pos < 0) {
        return core::Result<std::vector<std::uint8_t>>::fail(
            core::ErrorCode::IoError,
            "Failed to query size of file: " + path.string());
    }
    std::vector<std::uint8_t> bytes(static_cast<std::size_t>(end_pos));
    file.seekg(0, std::ios::beg);
    if (!bytes.empty()) {
        file.read(reinterpret_cast<char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
        if (!file) {
            return core::Result<std::vector<std::uint8_t>>::fail(
                core::ErrorCode::IoError,
                "Failed reading binary file: " + path.string());
        }
    }
    return core::Result<std::vector<std::uint8_t>>::ok(std::move(bytes));
}

core::Result<std::string> read_text_file(const std::filesystem::path& path) {
    std::ifstream file(path, std::ios::in);
    if (!file.is_open()) {
        return core::Result<std::string>::fail(
            core::ErrorCode::FileNotFound,
            "Unable to open text file: " + path.string());
    }
    std::ostringstream ss;
    ss << file.rdbuf();
    return core::Result<std::string>::ok(ss.str());
}

core::Result<void> write_binary_file(const std::filesystem::path& path,
                                     const void* data,
                                     std::size_t size) {
    std::error_code ec;
    if (path.has_parent_path()) {
        std::filesystem::create_directories(path.parent_path(), ec);
    }
    std::ofstream file(path, std::ios::binary | std::ios::trunc);
    if (!file.is_open()) {
        return core::Result<void>::fail(
            core::ErrorCode::IoError,
            "Unable to open file for writing: " + path.string());
    }
    if (size > 0 && data != nullptr) {
        file.write(static_cast<const char*>(data), static_cast<std::streamsize>(size));
    }
    if (!file.good()) {
        return core::Result<void>::fail(
            core::ErrorCode::IoError,
            "Failed writing binary file: " + path.string());
    }
    return core::Result<void>::ok();
}

} // namespace fs

Window::~Window() {
    shutdown();
}

KeyCode Window::map_glfw_key(int key) noexcept {
#if AETHER_HAS_GLFW
    switch (key) {
        case GLFW_KEY_ESCAPE: return KeyCode::Escape;
        case GLFW_KEY_SPACE: return KeyCode::Space;
        case GLFW_KEY_ENTER: return KeyCode::Enter;
        case GLFW_KEY_TAB: return KeyCode::Tab;
        case GLFW_KEY_W: return KeyCode::W;
        case GLFW_KEY_A: return KeyCode::A;
        case GLFW_KEY_S: return KeyCode::S;
        case GLFW_KEY_D: return KeyCode::D;
        case GLFW_KEY_Q: return KeyCode::Q;
        case GLFW_KEY_E: return KeyCode::E;
        case GLFW_KEY_R: return KeyCode::R;
        case GLFW_KEY_F: return KeyCode::F;
        case GLFW_KEY_V: return KeyCode::V;
        case GLFW_KEY_F1: return KeyCode::F1;
        case GLFW_KEY_F11: return KeyCode::F11;
        case GLFW_KEY_UP: return KeyCode::Up;
        case GLFW_KEY_DOWN: return KeyCode::Down;
        case GLFW_KEY_LEFT: return KeyCode::Left;
        case GLFW_KEY_RIGHT: return KeyCode::Right;
        case GLFW_KEY_LEFT_SHIFT: return KeyCode::LeftShift;
        case GLFW_KEY_RIGHT_SHIFT: return KeyCode::RightShift;
        default: return KeyCode::Unknown;
    }
#else
    (void)key;
    return KeyCode::Unknown;
#endif
}

core::Result<void> Window::initialize(const WindowDesc& desc) {
#if !AETHER_HAS_GLFW
    (void)desc;
    return core::Result<void>::fail(core::ErrorCode::PlatformError,
                                    "Windowing requested, but AETHER was built without GLFW");
#else
    glfwSetErrorCallback(glfw_error_callback);
    if (!glfwInit()) {
        return core::Result<void>::fail(core::ErrorCode::PlatformError,
                                        "glfwInit() failed (check DISPLAY/WAYLAND_DISPLAY or use --headless)");
    }
    glfw_initialized_ = true;

    if (!glfwVulkanSupported()) {
        shutdown();
        return core::Result<void>::fail(core::ErrorCode::UnsupportedHardware,
                                        "GLFW reports Vulkan is not supported on this platform");
    }

    glfwWindowHint(GLFW_CLIENT_API, GLFW_NO_API);
    glfwWindowHint(GLFW_RESIZABLE, desc.resizable ? GLFW_TRUE : GLFW_FALSE);

    GLFWmonitor* monitor = nullptr;
    int width = static_cast<int>(desc.width);
    int height = static_cast<int>(desc.height);
    if (desc.fullscreen) {
        monitor = glfwGetPrimaryMonitor();
        if (monitor) {
            if (const GLFWvidmode* mode = glfwGetVideoMode(monitor)) {
                width = mode->width;
                height = mode->height;
            }
        }
    }

    window_ = glfwCreateWindow(width, height, desc.title.c_str(), monitor, nullptr);
    if (!window_) {
        shutdown();
        return core::Result<void>::fail(core::ErrorCode::PlatformError,
                                        "glfwCreateWindow() failed");
    }

    fullscreen_ = desc.fullscreen && (monitor != nullptr);
    windowed_w_ = static_cast<int>(desc.width);
    windowed_h_ = static_cast<int>(desc.height);

    glfwSetWindowUserPointer(window_, this);

    glfwSetFramebufferSizeCallback(window_, [](GLFWwindow* w, int fb_w, int fb_h) {
        auto* self = static_cast<Window*>(glfwGetWindowUserPointer(w));
        if (!self) return;
        self->resized_flag_ = true;
        if (self->on_resize_) {
            self->on_resize_(static_cast<std::uint32_t>(std::max(0, fb_w)),
                             static_cast<std::uint32_t>(std::max(0, fb_h)));
        }
    });

    glfwSetWindowFocusCallback(window_, [](GLFWwindow* w, int focused) {
        if (auto* self = static_cast<Window*>(glfwGetWindowUserPointer(w))) {
            self->focused_ = (focused == GLFW_TRUE);
        }
    });

    glfwSetCursorPosCallback(window_, [](GLFWwindow* w, double x, double y) {
        if (auto* self = static_cast<Window*>(glfwGetWindowUserPointer(w))) {
            self->cursor_x_ = x;
            self->cursor_y_ = y;
        }
    });

    glfwSetKeyCallback(window_, [](GLFWwindow* w, int key, int /*scancode*/, int action, int /*mods*/) {
        auto* self = static_cast<Window*>(glfwGetWindowUserPointer(w));
        if (!self) return;
        const KeyCode kc = map_glfw_key(key);
        if (kc == KeyCode::Unknown) return;
        const std::size_t idx = static_cast<std::size_t>(kc);
        if (action == GLFW_PRESS) {
            self->keys_down_[idx] = true;
            self->keys_pressed_[idx] = true;
        } else if (action == GLFW_RELEASE) {
            self->keys_down_[idx] = false;
        }
    });

    glfwSetMouseButtonCallback(window_, [](GLFWwindow* w, int button, int action, int /*mods*/) {
        auto* self = static_cast<Window*>(glfwGetWindowUserPointer(w));
        if (!self) return;
        if (button >= 0 && button < static_cast<int>(MouseButton::Count)) {
            self->mouse_down_[static_cast<std::size_t>(button)] = (action != GLFW_RELEASE);
        }
    });

    return core::Result<void>::ok();
#endif
}

void Window::shutdown() noexcept {
#if AETHER_HAS_GLFW
    if (window_) {
        glfwDestroyWindow(window_);
        window_ = nullptr;
    }
    if (glfw_initialized_) {
        glfwTerminate();
        glfw_initialized_ = false;
    }
#endif
}

void Window::poll_events() noexcept {
#if AETHER_HAS_GLFW
    keys_pressed_.fill(false);
    glfwPollEvents();
#endif
}

void Window::wait_events_timeout(double seconds) noexcept {
#if AETHER_HAS_GLFW
    keys_pressed_.fill(false);
    glfwWaitEventsTimeout(seconds);
#else
    (void)seconds;
#endif
}

bool Window::should_close() const noexcept {
#if AETHER_HAS_GLFW
    return window_ ? (glfwWindowShouldClose(window_) == GLFW_TRUE) : true;
#else
    return true;
#endif
}

void Window::request_close() noexcept {
#if AETHER_HAS_GLFW
    if (window_) {
        glfwSetWindowShouldClose(window_, GLFW_TRUE);
    }
#endif
}

bool Window::is_minimized() const noexcept {
#if AETHER_HAS_GLFW
    if (!window_) return true;
    int fb_w = 0, fb_h = 0;
    glfwGetFramebufferSize(window_, &fb_w, &fb_h);
    return fb_w <= 0 || fb_h <= 0 || glfwGetWindowAttrib(window_, GLFW_ICONIFIED) == GLFW_TRUE;
#else
    return true;
#endif
}

bool Window::consume_resized() noexcept {
    const bool r = resized_flag_;
    resized_flag_ = false;
    return r;
}

void Window::set_fullscreen(bool fullscreen) {
#if AETHER_HAS_GLFW
    if (!window_ || fullscreen == fullscreen_) return;
    if (fullscreen) {
        glfwGetWindowPos(window_, &windowed_x_, &windowed_y_);
        glfwGetWindowSize(window_, &windowed_w_, &windowed_h_);
        if (GLFWmonitor* mon = glfwGetPrimaryMonitor()) {
            if (const GLFWvidmode* mode = glfwGetVideoMode(mon)) {
                glfwSetWindowMonitor(window_, mon, 0, 0, mode->width, mode->height, mode->refreshRate);
                fullscreen_ = true;
            }
        }
    } else {
        glfwSetWindowMonitor(window_, nullptr, windowed_x_, windowed_y_,
                             std::max(1, windowed_w_), std::max(1, windowed_h_), 0);
        fullscreen_ = false;
    }
    resized_flag_ = true;
#else
    (void)fullscreen;
#endif
}

void Window::set_title(std::string_view title) {
#if AETHER_HAS_GLFW
    if (window_) {
        const std::string s(title);
        glfwSetWindowTitle(window_, s.c_str());
    }
#else
    (void)title;
#endif
}

void Window::set_cursor_visible(bool visible) {
#if AETHER_HAS_GLFW
    if (window_) {
        glfwSetInputMode(window_, GLFW_CURSOR, visible ? GLFW_CURSOR_NORMAL : GLFW_CURSOR_DISABLED);
    }
#else
    (void)visible;
#endif
}

WindowExtent Window::extent() const noexcept {
    WindowExtent ext;
#if AETHER_HAS_GLFW
    if (window_) {
        int lw = 0, lh = 0, fw = 0, fh = 0;
        glfwGetWindowSize(window_, &lw, &lh);
        glfwGetFramebufferSize(window_, &fw, &fh);
        float sx = 1.0f, sy = 1.0f;
        glfwGetWindowContentScale(window_, &sx, &sy);
        ext.logical_width = static_cast<std::uint32_t>(std::max(0, lw));
        ext.logical_height = static_cast<std::uint32_t>(std::max(0, lh));
        ext.framebuffer_width = static_cast<std::uint32_t>(std::max(0, fw));
        ext.framebuffer_height = static_cast<std::uint32_t>(std::max(0, fh));
        ext.content_scale_x = sx;
        ext.content_scale_y = sy;
    }
#endif
    return ext;
}

bool Window::is_key_down(KeyCode key) const noexcept {
    return keys_down_[static_cast<std::size_t>(key)];
}

bool Window::was_key_pressed(KeyCode key) const noexcept {
    return keys_pressed_[static_cast<std::size_t>(key)];
}

bool Window::is_mouse_down(MouseButton button) const noexcept {
    return mouse_down_[static_cast<std::size_t>(button)];
}

std::vector<const char*> Window::required_vulkan_instance_extensions() const {
    std::vector<const char*> exts;
#if AETHER_HAS_GLFW
    std::uint32_t count = 0;
    if (const char** raw = glfwGetRequiredInstanceExtensions(&count)) {
        exts.assign(raw, raw + count);
    }
#endif
    return exts;
}

} // namespace aether::platform
