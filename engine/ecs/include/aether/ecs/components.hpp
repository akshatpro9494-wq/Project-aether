#pragma once

#include "aether/math/math.hpp"

#include <cstdint>
#include <string>

namespace aether::ecs {

struct TransformComponent {
    math::Transform transform{};
    math::Vec3 angular_velocity{0.0f, 0.0f, 0.0f};
};

struct NameComponent {
    std::string name;
};

struct CameraComponent {
    float fov_y_radians{math::radians(60.0f)};
    float near_plane{0.1f};
    float far_plane{100.0f};
    bool primary{true};
};

struct RenderableComponent {
    std::uint32_t mesh_id{0};
    math::Vec4 tint{1.0f, 1.0f, 1.0f, 1.0f};
    float phase_offset{0.0f};
    bool visible{true};
};

} // namespace aether::ecs
