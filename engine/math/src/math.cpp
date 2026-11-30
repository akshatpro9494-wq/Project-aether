#include "aether/math/math.hpp"

#include <glm/gtx/quaternion.hpp>

namespace aether::math {

Mat4 Transform::to_matrix() const noexcept {
    const Mat4 t = glm::translate(Mat4(1.0f), position);
    const Mat4 r = glm::toMat4(glm::normalize(rotation));
    const Mat4 s = glm::scale(Mat4(1.0f), scale);
    return t * r * s;
}

Vec3 Transform::forward() const noexcept {
    return glm::normalize(rotation * kWorldForward);
}

Vec3 Transform::right() const noexcept {
    return glm::normalize(rotation * kWorldRight);
}

Vec3 Transform::up() const noexcept {
    return glm::normalize(rotation * kWorldUp);
}

Mat4 translate(const Vec3& offset) noexcept {
    return glm::translate(Mat4(1.0f), offset);
}

Mat4 rotate(const Quat& orientation) noexcept {
    return glm::toMat4(glm::normalize(orientation));
}

Mat4 rotate_axis_angle(const Vec3& axis, float angle_radians) noexcept {
    return glm::toMat4(glm::angleAxis(angle_radians, glm::normalize(axis)));
}

Mat4 scale_matrix(const Vec3& factors) noexcept {
    return glm::scale(Mat4(1.0f), factors);
}

Mat4 look_at(const Vec3& eye, const Vec3& target, const Vec3& up) noexcept {
    return glm::lookAtRH(eye, target, up);
}

Mat4 perspective_reverse_z(float fov_y_radians,
                           float aspect_ratio,
                           float near_plane,
                           float far_plane) noexcept {
    const float f = 1.0f / std::tan(fov_y_radians * 0.5f);
    Mat4 proj(0.0f);
    proj[0][0] = f / aspect_ratio;
    proj[1][1] = -f; // Vulkan Y-down
    proj[2][2] = near_plane / (far_plane - near_plane);
    proj[2][3] = -1.0f;
    proj[3][2] = (far_plane * near_plane) / (far_plane - near_plane);
    return proj;
}

Mat4 perspective_infinite_reverse_z(float fov_y_radians,
                                    float aspect_ratio,
                                    float near_plane) noexcept {
    const float f = 1.0f / std::tan(fov_y_radians * 0.5f);
    Mat4 proj(0.0f);
    proj[0][0] = f / aspect_ratio;
    proj[1][1] = -f; // Vulkan Y-down
    proj[2][2] = 0.0f;
    proj[2][3] = -1.0f;
    proj[3][2] = near_plane;
    return proj;
}

Mat4 orthographic_reverse_z(float left,
                            float right,
                            float bottom,
                            float top,
                            float near_plane,
                            float far_plane) noexcept {
    Mat4 proj(1.0f);
    proj[0][0] = 2.0f / (right - left);
    proj[1][1] = -2.0f / (top - bottom); // Vulkan Y-down
    proj[2][2] = 1.0f / (far_plane - near_plane);
    proj[3][0] = -(right + left) / (right - left);
    proj[3][1] = (top + bottom) / (top - bottom);
    proj[3][2] = far_plane / (far_plane - near_plane);
    return proj;
}

} // namespace aether::math
