#pragma once

#include <algorithm>
#include <array>
#include <cassert>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <memory>
#include <tuple>
#include <typeindex>
#include <unordered_map>
#include <utility>
#include <vector>

namespace aether::ecs {

struct EntityId {
    std::uint32_t index{kInvalidIndex};
    std::uint32_t generation{0};

    static constexpr std::uint32_t kInvalidIndex = std::numeric_limits<std::uint32_t>::max();

    [[nodiscard]] constexpr bool is_null() const noexcept { return index == kInvalidIndex; }
    [[nodiscard]] constexpr explicit operator bool() const noexcept { return !is_null(); }
    [[nodiscard]] constexpr bool operator==(const EntityId& rhs) const noexcept = default;
};

inline constexpr EntityId kNullEntity{};

class IComponentPool {
public:
    virtual ~IComponentPool() = default;
    virtual bool remove(EntityId entity) = 0;
    virtual void clear() noexcept = 0;
    [[nodiscard]] virtual bool contains(EntityId entity) const noexcept = 0;
    [[nodiscard]] virtual std::size_t size() const noexcept = 0;
};

// Paged sparse-set storage for contiguous, cache-friendly component iteration.
// Thread-safety contract:
// - Concurrent reads across disjoint ComponentPool<T> instances are safe.
// - Structural mutations (emplace, remove, create_entity, destroy_entity) require exclusive access.
// - Pointers/references to elements inside ComponentPool<T> may be invalidated on emplace (reallocation)
//   or remove (swap-and-pop) on that same component type T.
template <typename T>
class ComponentPool final : public IComponentPool {
public:
    static constexpr std::size_t kPageSize = 4096;
    static constexpr std::uint32_t kEmptySlot = std::numeric_limits<std::uint32_t>::max();

    template <typename... Args>
    T& emplace(EntityId entity, Args&&... args) {
        if (contains(entity)) {
            const std::uint32_t dense_idx = sparse_lookup(entity.index);
            dense_data_[dense_idx] = T(std::forward<Args>(args)...);
            return dense_data_[dense_idx];
        }

        const std::uint32_t dense_idx = static_cast<std::uint32_t>(dense_data_.size());
        dense_entities_.push_back(entity);
        dense_data_.emplace_back(std::forward<Args>(args)...);
        sparse_assign(entity.index, dense_idx);
        return dense_data_.back();
    }

    bool remove(EntityId entity) override {
        if (!contains(entity)) {
            return false;
        }
        const std::uint32_t dense_idx = sparse_lookup(entity.index);
        const std::uint32_t last_idx = static_cast<std::uint32_t>(dense_data_.size() - 1);

        if (dense_idx != last_idx) {
            const EntityId moved_entity = dense_entities_[last_idx];
            dense_entities_[dense_idx] = moved_entity;
            dense_data_[dense_idx] = std::move(dense_data_[last_idx]);
            sparse_assign(moved_entity.index, dense_idx);
        }

        dense_entities_.pop_back();
        dense_data_.pop_back();
        sparse_assign(entity.index, kEmptySlot);
        return true;
    }

    void clear() noexcept override {
        dense_entities_.clear();
        dense_data_.clear();
        sparse_pages_.clear();
    }

    [[nodiscard]] bool contains(EntityId entity) const noexcept override {
        if (entity.is_null()) return false;
        const std::uint32_t dense_idx = sparse_lookup(entity.index);
        return dense_idx != kEmptySlot &&
               dense_idx < dense_entities_.size() &&
               dense_entities_[dense_idx] == entity;
    }

    [[nodiscard]] T* try_get(EntityId entity) noexcept {
        if (!contains(entity)) return nullptr;
        return &dense_data_[sparse_lookup(entity.index)];
    }

    [[nodiscard]] const T* try_get(EntityId entity) const noexcept {
        if (!contains(entity)) return nullptr;
        return &dense_data_[sparse_lookup(entity.index)];
    }

    [[nodiscard]] T& get(EntityId entity) {
        T* ptr = try_get(entity);
        assert(ptr != nullptr && "Entity does not possess requested component");
        return *ptr;
    }

    [[nodiscard]] const T& get(EntityId entity) const {
        const T* ptr = try_get(entity);
        assert(ptr != nullptr && "Entity does not possess requested component");
        return *ptr;
    }

    [[nodiscard]] std::size_t size() const noexcept override { return dense_data_.size(); }
    [[nodiscard]] const std::vector<EntityId>& entities() const noexcept { return dense_entities_; }
    [[nodiscard]] std::vector<T>& data() noexcept { return dense_data_; }
    [[nodiscard]] const std::vector<T>& data() const noexcept { return dense_data_; }

    void reserve(std::size_t count) {
        dense_entities_.reserve(count);
        dense_data_.reserve(count);
    }

private:
    using Page = std::array<std::uint32_t, kPageSize>;

    [[nodiscard]] std::uint32_t sparse_lookup(std::uint32_t entity_index) const noexcept {
        const std::size_t page_idx = entity_index / kPageSize;
        if (page_idx >= sparse_pages_.size() || !sparse_pages_[page_idx]) {
            return kEmptySlot;
        }
        return (*sparse_pages_[page_idx])[entity_index % kPageSize];
    }

    void sparse_assign(std::uint32_t entity_index, std::uint32_t dense_idx) {
        const std::size_t page_idx = entity_index / kPageSize;
        if (page_idx >= sparse_pages_.size()) {
            sparse_pages_.resize(page_idx + 1);
        }
        if (!sparse_pages_[page_idx]) {
            auto page = std::make_unique<Page>();
            page->fill(kEmptySlot);
            sparse_pages_[page_idx] = std::move(page);
        }
        (*sparse_pages_[page_idx])[entity_index % kPageSize] = dense_idx;
    }

    std::vector<EntityId> dense_entities_;
    std::vector<T> dense_data_;
    std::vector<std::unique_ptr<Page>> sparse_pages_;
};

class Registry {
public:
    Registry() = default;
    ~Registry() { clear(); }

    Registry(const Registry&) = delete;
    Registry& operator=(const Registry&) = delete;
    Registry(Registry&&) noexcept = default;
    Registry& operator=(Registry&&) noexcept = default;

    [[nodiscard]] EntityId create_entity();
    bool destroy_entity(EntityId entity);
    [[nodiscard]] bool is_valid(EntityId entity) const noexcept;
    [[nodiscard]] std::size_t alive_count() const noexcept { return alive_count_; }
    void reserve_entities(std::size_t count);
    void clear() noexcept;

    template <typename T>
    ComponentPool<T>& register_component() {
        const std::type_index tid(typeid(T));
        auto it = pools_.find(tid);
        if (it == pools_.end()) {
            auto pool = std::make_unique<ComponentPool<T>>();
            auto* raw = pool.get();
            pools_.emplace(tid, std::move(pool));
            return *raw;
        }
        return *static_cast<ComponentPool<T>*>(it->second.get());
    }

    template <typename T>
    [[nodiscard]] ComponentPool<T>* pool() noexcept {
        auto it = pools_.find(std::type_index(typeid(T)));
        if (it == pools_.end()) return nullptr;
        return static_cast<ComponentPool<T>*>(it->second.get());
    }

    template <typename T>
    [[nodiscard]] const ComponentPool<T>* pool() const noexcept {
        auto it = pools_.find(std::type_index(typeid(T)));
        if (it == pools_.end()) return nullptr;
        return static_cast<const ComponentPool<T>*>(it->second.get());
    }

    template <typename T, typename... Args>
    T& emplace(EntityId entity, Args&&... args) {
        assert(is_valid(entity) && "Cannot emplace component onto stale/invalid entity");
        return register_component<T>().emplace(entity, std::forward<Args>(args)...);
    }

    template <typename T>
    bool remove(EntityId entity) {
        if (!is_valid(entity)) return false;
        auto* p = pool<T>();
        return p ? p->remove(entity) : false;
    }

    template <typename T>
    [[nodiscard]] bool has(EntityId entity) const noexcept {
        if (!is_valid(entity)) return false;
        const auto* p = pool<T>();
        return p ? p->contains(entity) : false;
    }

    template <typename T>
    [[nodiscard]] T* try_get(EntityId entity) noexcept {
        if (!is_valid(entity)) return nullptr;
        auto* p = pool<T>();
        return p ? p->try_get(entity) : nullptr;
    }

    template <typename T>
    [[nodiscard]] const T* try_get(EntityId entity) const noexcept {
        if (!is_valid(entity)) return nullptr;
        const auto* p = pool<T>();
        return p ? p->try_get(entity) : nullptr;
    }

    template <typename T>
    [[nodiscard]] T& get(EntityId entity) {
        assert(is_valid(entity) && "Cannot get component from stale/invalid entity");
        auto* p = pool<T>();
        assert(p != nullptr && "Component type is not registered");
        return p->get(entity);
    }

    template <typename T>
    [[nodiscard]] const T& get(EntityId entity) const {
        assert(is_valid(entity) && "Cannot get component from stale/invalid entity");
        const auto* p = pool<T>();
        assert(p != nullptr && "Component type is not registered");
        return p->get(entity);
    }

    // Multi-component query driving iteration from the smallest component pool.
    template <typename... Ts, typename Fn>
    void view(Fn&& fn) {
        static_assert(sizeof...(Ts) > 0, "Registry::view requires at least one component type");
        auto pools_tuple = std::make_tuple(pool<Ts>()...);
        if ((!std::get<ComponentPool<Ts>*>(pools_tuple) || ...)) {
            return;
        }

        // Fast path for single-component iteration: direct dense scan
        if constexpr (sizeof...(Ts) == 1) {
            auto* p = std::get<0>(pools_tuple);
            const auto& ents = p->entities();
            auto& data = p->data();
            const std::size_t n = ents.size();
            for (std::size_t i = 0; i < n; ++i) {
                fn(ents[i], data[i]);
            }
            return;
        }

        // Find smallest pool to minimize probing
        const std::array<const IComponentPool*, sizeof...(Ts)> base_pools{
            static_cast<const IComponentPool*>(std::get<ComponentPool<Ts>*>(pools_tuple))...
        };
        std::size_t min_idx = 0;
        std::size_t min_size = base_pools[0]->size();
        for (std::size_t i = 1; i < base_pools.size(); ++i) {
            if (base_pools[i]->size() < min_size) {
                min_size = base_pools[i]->size();
                min_idx = i;
            }
        }
        if (min_size == 0) return;

        dispatch_view<Ts...>(pools_tuple, min_idx, std::forward<Fn>(fn), std::index_sequence_for<Ts...>{});
    }

private:
    template <typename... Ts, typename Tuple, typename Fn, std::size_t... Is>
    void dispatch_view(Tuple& pools_tuple, std::size_t min_idx, Fn&& fn, std::index_sequence<Is...>) {
        // Dispatch based on which pool is smallest
        const auto drive = [&](auto* driver_pool) {
            const auto& ents = driver_pool->entities();
            for (std::size_t i = 0; i < ents.size(); ++i) {
                const EntityId e = ents[i];
                if ((std::get<Is>(pools_tuple)->contains(e) && ...)) {
                    fn(e, std::get<Is>(pools_tuple)->get(e)...);
                }
            }
        };

        (([&]() {
            if (Is == min_idx) {
                drive(std::get<Is>(pools_tuple));
            }
        }()), ...);
    }

    struct Slot {
        std::uint32_t generation{0};
        bool alive{false};
    };

    std::vector<Slot> slots_;
    std::vector<std::uint32_t> free_indices_;
    std::size_t alive_count_{0};
    std::unordered_map<std::type_index, std::unique_ptr<IComponentPool>> pools_;
};

} // namespace aether::ecs
