#pragma once

#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>

#include <cmath>

namespace aether::math {

// ============================================================================
// AETHER Spatial & Mathematical Conventions
// ============================================================================
// - Coordinate System : Right-handed (+X = Right, +Y = Up, -Z = Forward)
// - World Distance    : Metres (1.0 unit = 1.0 m)
// - Angle Units       : Radians internally
// - Matrix Storage    : Column-major (matches GLM & Slang -matrix-layout-column-major)
// - Matrix Multiply   : Column vectors (M * v, T * R * S)
// - Clip Space Depth  : Vulkan [0, 1] Reverse-Z (near -> 1.0, far -> 0.0)
// - Clip Space Y-Axis : Vulkan Y-down (-1 = top of viewport, +1 = bottom)
// ============================================================================

using Vec2 = glm::vec2;
using Vec3 = glm::vec3;
using Vec4 = glm::vec4;
using IVec2 = glm::ivec2;
using IVec3 = glm::ivec3;
using UVec2 = glm::uvec2;
using UVec3 = glm::uvec3;
using Mat3 = glm::mat3;
using Mat4 = glm::mat4;
using Quat = glm::quat;

inline constexpr float kPi = 3.14159265358979323846f;
inline constexpr float kTwoPi = 2.0f * kPi;
inline constexpr Vec3 kWorldRight{1.0f, 0.0f, 0.0f};
inline constexpr Vec3 kWorldUp{0.0f, 1.0f, 0.0f};
inline constexpr Vec3 kWorldForward{0.0f, 0.0f, -1.0f};

[[nodiscard]] constexpr float radians(float degrees) noexcept {
    return degrees * (kPi / 180.0f);
}

[[nodiscard]] constexpr float degrees(float rad) noexcept {
    return rad * (180.0f / kPi);
}

struct Transform {
    Vec3 position{0.0f, 0.0f, 0.0f};
    Quat rotation{1.0f, 0.0f, 0.0f, 0.0f}; // identity (w, x, y, z)
    Vec3 scale{1.0f, 1.0f, 1.0f};

    [[nodiscard]] Mat4 to_matrix() const noexcept;
    [[nodiscard]] Vec3 forward() const noexcept;
    [[nodiscard]] Vec3 right() const noexcept;
    [[nodiscard]] Vec3 up() const noexcept;
};

[[nodiscard]] Mat4 translate(const Vec3& offset) noexcept;
[[nodiscard]] Mat4 rotate(const Quat& orientation) noexcept;
[[nodiscard]] Mat4 rotate_axis_angle(const Vec3& axis, float angle_radians) noexcept;
[[nodiscard]] Mat4 scale_matrix(const Vec3& factors) noexcept;

// Right-handed look-at view matrix (+Y up, -Z forward in view space).
[[nodiscard]] Mat4 look_at(const Vec3& eye, const Vec3& target, const Vec3& up = kWorldUp) noexcept;

// Reverse-Z finite perspective projection for Vulkan clip space (Y-down, near->1.0, far->0.0).
[[nodiscard]] Mat4 perspective_reverse_z(float fov_y_radians,
                                         float aspect_ratio,
                                         float near_plane,
                                         float far_plane) noexcept;

// Reverse-Z infinite-far perspective projection for Vulkan clip space (Y-down, near->1.0, inf->0.0).
[[nodiscard]] Mat4 perspective_infinite_reverse_z(float fov_y_radians,
                                                  float aspect_ratio,
                                                  float near_plane) noexcept;

// Reverse-Z orthographic projection for Vulkan clip space (Y-down, near->1.0, far->0.0).
[[nodiscard]] Mat4 orthographic_reverse_z(float left,
                                          float right,
                                          float bottom,
                                          float top,
                                          float near_plane,
                                          float far_plane) noexcept;

} // namespace aether::math
