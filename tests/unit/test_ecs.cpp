#include <catch2/catch_test_macros.hpp>

#include "aether/ecs/components.hpp"
#include "aether/ecs/registry.hpp"

#include <atomic>
#include <string>
#include <vector>

namespace {
struct TrackedLifetime {
    static inline std::atomic<int> live_instances{0};
    std::string label;

    TrackedLifetime(std::string s = "default") : label(std::move(s)) {
        live_instances.fetch_add(1, std::memory_order_relaxed);
    }
    TrackedLifetime(const TrackedLifetime& o) : label(o.label) {
        live_instances.fetch_add(1, std::memory_order_relaxed);
    }
    TrackedLifetime(TrackedLifetime&& o) noexcept : label(std::move(o.label)) {
        live_instances.fetch_add(1, std::memory_order_relaxed);
    }
    TrackedLifetime& operator=(const TrackedLifetime&) = default;
    TrackedLifetime& operator=(TrackedLifetime&&) noexcept = default;
    ~TrackedLifetime() {
        live_instances.fetch_sub(1, std::memory_order_relaxed);
    }
};
} // namespace

TEST_CASE("ECS entity recycling, stale handle rejection, and component queries", "[ecs]") {
    aether::ecs::Registry reg;

    const auto e0 = reg.create_entity();
    const auto e1 = reg.create_entity();
    REQUIRE(reg.is_valid(e0));
    REQUIRE(reg.is_valid(e1));
    REQUIRE(reg.alive_count() == 2);

    reg.emplace<aether::ecs::TransformComponent>(e0);
    reg.emplace<aether::ecs::RenderableComponent>(e0);
    reg.emplace<aether::ecs::TransformComponent>(e1);

    std::vector<aether::ecs::EntityId> matched;
    reg.view<aether::ecs::TransformComponent, aether::ecs::RenderableComponent>(
        [&](aether::ecs::EntityId id, aether::ecs::TransformComponent&, aether::ecs::RenderableComponent&) {
            matched.push_back(id);
        });
    REQUIRE(matched.size() == 1);
    REQUIRE(matched[0] == e0);

    // Destroy e0 and recycle slot -> generation increments, stale e0 rejected
    REQUIRE(reg.destroy_entity(e0));
    REQUIRE(!reg.is_valid(e0));
    REQUIRE(!reg.has<aether::ecs::TransformComponent>(e0));
    REQUIRE(reg.try_get<aether::ecs::TransformComponent>(e0) == nullptr);

    const auto e0_recycled = reg.create_entity();
    REQUIRE(e0_recycled.index == e0.index);
    REQUIRE(e0_recycled.generation == e0.generation + 1);
    REQUIRE(!reg.is_valid(e0));
    REQUIRE(reg.is_valid(e0_recycled));

    // Removal preserves swap-and-pop integrity for remaining entities
    reg.emplace<aether::ecs::RenderableComponent>(e0_recycled, aether::ecs::RenderableComponent{.mesh_id = 7});
    reg.emplace<aether::ecs::RenderableComponent>(e1, aether::ecs::RenderableComponent{.mesh_id = 9});
    REQUIRE(reg.remove<aether::ecs::RenderableComponent>(e0_recycled));
    REQUIRE(!reg.has<aether::ecs::RenderableComponent>(e0_recycled));
    REQUIRE(reg.get<aether::ecs::RenderableComponent>(e1).mesh_id == 9);
}

TEST_CASE("ECS non-trivial component lifetimes are properly destroyed", "[ecs]") {
    TrackedLifetime::live_instances.store(0);
    {
        aether::ecs::Registry reg;
        std::vector<aether::ecs::EntityId> ents;
        for (int i = 0; i < 100; ++i) {
            auto e = reg.create_entity();
            reg.emplace<TrackedLifetime>(e, "item_" + std::to_string(i));
            ents.push_back(e);
        }
        REQUIRE(TrackedLifetime::live_instances.load() == 100);

        for (int i = 0; i < 40; ++i) {
            reg.destroy_entity(ents[static_cast<std::size_t>(i)]);
        }
        REQUIRE(TrackedLifetime::live_instances.load() == 60);
    }
    REQUIRE(TrackedLifetime::live_instances.load() == 0);
}
