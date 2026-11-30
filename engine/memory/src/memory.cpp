#include "aether/memory/frame_arena.hpp"

#include <algorithm>
#include <cassert>

namespace aether::memory {

namespace {
[[nodiscard]] std::size_t align_up(std::size_t value, std::size_t alignment) noexcept {
    const std::size_t mask = alignment - 1;
    return (value + mask) & ~mask;
}
} // namespace

FrameArena::FrameArena(std::size_t capacity_bytes)
    : buffer_(capacity_bytes > 0 ? capacity_bytes : 4096ULL) {}

FrameArena::~FrameArena() = default;

void* FrameArena::allocate(std::size_t size, std::size_t alignment) {
    if (size == 0) {
        size = 1;
    }
    if (alignment == 0 || (alignment & (alignment - 1)) != 0) {
        alignment = alignof(std::max_align_t);
    }

    const std::uintptr_t base = reinterpret_cast<std::uintptr_t>(buffer_.data());
    const std::uintptr_t current = base + offset_;
    const std::uintptr_t aligned_ptr = align_up(current, alignment);
    const std::size_t aligned_offset = static_cast<std::size_t>(aligned_ptr - base);
    if (aligned_offset + size <= buffer_.size()) {
        void* ptr = reinterpret_cast<void*>(aligned_ptr);
        offset_ = aligned_offset + size;
        peak_used_ = std::max(peak_used_, offset_);
        ++allocation_count_;
        return ptr;
    }

    // Overflow fallback: safely allocate aligned extra storage released on reset()
    const std::size_t total = size + alignment;
    auto block = std::make_unique<std::byte[]>(total);
    const std::uintptr_t raw = reinterpret_cast<std::uintptr_t>(block.get());
    const std::uintptr_t overflow_aligned = align_up(raw, alignment);
    void* result = reinterpret_cast<void*>(overflow_aligned);
    overflow_blocks_.push_back(std::move(block));
    ++allocation_count_;
    return result;
}

void FrameArena::reset() noexcept {
    offset_ = 0;
    allocation_count_ = 0;
    overflow_blocks_.clear();
}

ArenaStats FrameArena::stats() const noexcept {
    return ArenaStats{
        .capacity_bytes = buffer_.size(),
        .used_bytes = offset_,
        .peak_used_bytes = peak_used_,
        .allocation_count = allocation_count_,
        .overflow_heap_allocations = overflow_blocks_.size(),
    };
}

} // namespace aether::memory
