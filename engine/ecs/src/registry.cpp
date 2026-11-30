#include "aether/ecs/registry.hpp"

namespace aether::ecs {

EntityId Registry::create_entity() {
    if (!free_indices_.empty()) {
        const std::uint32_t idx = free_indices_.back();
        free_indices_.pop_back();
        slots_[idx].alive = true;
        ++alive_count_;
        return EntityId{idx, slots_[idx].generation};
    }

    const std::uint32_t idx = static_cast<std::uint32_t>(slots_.size());
    slots_.push_back(Slot{0, true});
    ++alive_count_;
    return EntityId{idx, 0};
}

bool Registry::destroy_entity(EntityId entity) {
    if (!is_valid(entity)) {
        return false;
    }

    for (auto& [tid, pool_ptr] : pools_) {
        (void)tid;
        pool_ptr->remove(entity);
    }

    Slot& slot = slots_[entity.index];
    slot.alive = false;
    ++slot.generation;
    free_indices_.push_back(entity.index);
    --alive_count_;
    return true;
}

bool Registry::is_valid(EntityId entity) const noexcept {
    if (entity.is_null() || entity.index >= slots_.size()) {
        return false;
    }
    const Slot& slot = slots_[entity.index];
    return slot.alive && slot.generation == entity.generation;
}

void Registry::reserve_entities(std::size_t count) {
    slots_.reserve(count);
    free_indices_.reserve(count / 4);
}

void Registry::clear() noexcept {
    for (auto& [tid, pool_ptr] : pools_) {
        (void)tid;
        pool_ptr->clear();
    }
    slots_.clear();
    free_indices_.clear();
    alive_count_ = 0;
}

} // namespace aether::ecs
