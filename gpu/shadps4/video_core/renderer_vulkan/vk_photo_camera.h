// SPDX-License-Identifier: GPL-2.0-or-later
// wipeout: the camera of the scene in the game's photo mode. No Vulkan here, so
// tests/test_photo_camera.cpp runs without a device.
#pragma once

#include <array>
#include <cmath>
#include <optional>

namespace Vulkan::Photo {

using Vec3 = std::array<float, 3>;

[[nodiscard]] inline float Dot(const Vec3& a, const Vec3& b) noexcept {
    return a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
}

struct Camera {
    Vec3 position{}, right{}, up{}, forward{}; ///< world space, axes of unit length
};

/// The scene's vertex constants with the camera: 272 bytes in buffer 0, world to clip at float 16.
inline constexpr unsigned CameraBufferSize = 272;
inline constexpr unsigned CameraBufferOffset = 16;

/// The camera of a world to clip matrix for row vectors (clip = [world 1] * m). Nothing when `m` is not
/// a perspective camera with a unit forward axis and square, centred axes.
[[nodiscard]] inline std::optional<Camera> ReadCamera(const float* m) noexcept {
    const auto column = [m](int c) { return Vec3{m[c], m[4 + c], m[8 + c]}; };
    const Vec3 x = column(0), y = column(1), z = column(2), w = column(3);
    const float nx = std::sqrt(Dot(x, x)), ny = std::sqrt(Dot(y, y));
    // Written so that a NaN fails as well.
    if (!(std::abs(Dot(w, w) - 1.0f) < 4e-3f && nx > 0.05f && ny > 0.05f && nx < 100.0f &&
          ny < 100.0f)) {
        return std::nullopt;
    }
    if (!(std::abs(Dot(x, y)) < 0.02f * nx * ny && std::abs(Dot(x, w)) < 0.02f * nx &&
          std::abs(Dot(y, w)) < 0.02f * ny)) {
        return std::nullopt;
    }
    for (int i = 0; i < 3; ++i) {
        if (!(std::abs(z[i] - w[i]) < 1e-2f)) {
            return std::nullopt;
        }
    }
    Camera camera;
    for (int i = 0; i < 3; ++i) {
        camera.right[i] = x[i] / nx;
        camera.up[i] = y[i] / ny;
        camera.forward[i] = w[i];
    }
    if (!(m[14] - Dot(z, w) / Dot(w, w) * m[15] < 0.0f)) {
        return std::nullopt; // depth must grow with the distance
    }
    for (int i = 0; i < 3; ++i) {
        camera.position[i] = -(camera.right[i] * m[12] / nx + camera.up[i] * m[13] / ny +
                               camera.forward[i] * m[15]);
    }
    return camera;
}

} // namespace Vulkan::Photo
