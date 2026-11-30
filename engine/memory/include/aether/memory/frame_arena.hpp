#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <type_traits>
#include <vector>

namespace aether::memory {

struct ArenaStats {
    std::size_t capacity_bytes{0};
    std::size_t used_bytes{0};
    std::size_t peak_used_bytes{0};
    std::size_t allocation_count{0};
    std::size_t overflow_heap_allocations{0};
};

// Lightweight frame-local linear arena allocator.
// Reset once at the beginning of each frame to eliminate per-frame heap churn.
class FrameArena {
public:
    explicit FrameArena(std::size_t capacity_bytes = 512ULL * 1024ULL);
    ~FrameArena();

    FrameArena(const FrameArena&) = delete;
    FrameArena& operator=(const FrameArena&) = delete;
    FrameArena(FrameArena&&) noexcept = default;
    FrameArena& operator=(FrameArena&&) noexcept = default;

    [[nodiscard]] void* allocate(std::size_t size, std::size_t alignment = alignof(std::max_align_t));

    template <typename T>
    [[nodiscard]] std::span<T> allocate_array(std::size_t count) {
        static_assert(std::is_trivially_destructible_v<T>,
                      "FrameArena::allocate_array requires trivially destructible types");
        if (count == 0) {
            return {};
        }
        void* mem = allocate(sizeof(T) * count, alignof(T));
        T* ptr = new (mem) T[count]();
        return std::span<T>(ptr, count);
    }

    void reset() noexcept;

    [[nodiscard]] ArenaStats stats() const noexcept;

private:
    std::vector<std::byte> buffer_;
    std::size_t offset_{0};
    std::size_t peak_used_{0};
    std::size_t allocation_count_{0};
    std::vector<std::unique_ptr<std::byte[]>> overflow_blocks_;
};

} // namespace aether::memory
