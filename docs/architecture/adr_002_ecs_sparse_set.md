# ADR-002: Sparse-Set Architecture for AETHER World (ECS)

## Context
AETHER World must support fast entity creation/destruction, generation-safe entity identifiers, arbitrary POD and non-trivial C++ components without inheritance, and cache-friendly iteration across 1,000 to 1,000,000+ entities.

## Decision
Implement a **Sparse-Set ECS** (`aether::ecs::Registry`) with:
- 64-bit `EntityId` packing a 32-bit slot index and 32-bit generation counter (free-list recycled slots).
- Type-erased `IComponentPool` holding a typed `ComponentPool<T>` containing dense packed `T` values, dense parallel `EntityId` array, and paged sparse index mapping.
- Swap-and-pop removal for $O(1)$ deletion while keeping component arrays tightly contiguous.
- Multi-component `view<Components...>()` iterating over the smallest pool and probing the remaining sparse sets in $O(1)$ per entity.

## Alternatives Considered
1. **Archetype / Chunk ECS (like Flecs/Bevy)**: Faster when iterating many components across fixed archetypes, but significantly higher complexity for structural changes (moving components between archetypes on add/remove) and non-trivial C++ destructors.
2. **Bitset-only dense arrays**: Wastes memory on sparse components when entity counts reach 1M.

## Reasons for the Decision
Sparse sets give $O(1)$ insertion, removal, and point lookup, contiguous cache-linear component iteration, and clean C++ move/destroy semantics without requiring component base classes. Paging the sparse array (`4096` entries per page) avoids giant contiguous allocations when high entity indices exist sparsely.

## Trade-offs
- Multi-component view iteration performs one sparse-page lookup per secondary component per matching entity (mitigated by driving iteration from the smallest component pool).
- **Reference invalidation**: Pointers/references to components in `ComponentPool<T>` may be invalidated upon insertion (vector reallocation) or removal (swap-and-pop) on that same component type.
- **Thread safety**: Concurrent reads of disjoint component pools are safe; structural modifications (`create`, `destroy`, `emplace`, `remove`) must occur on the main thread or an exclusive sync point.

## Future Implications
Archetype grouping or chunked storage can be introduced behind the same `Registry` / `View` API if profiling in v0.3+ shows multi-component iteration becoming a bottleneck.
