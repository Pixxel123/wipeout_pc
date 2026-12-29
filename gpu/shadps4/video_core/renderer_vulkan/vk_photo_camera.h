// SPDX-License-Identifier: GPL-2.0-or-later
// wipeout: whether the game's photo mode is open, and the camera of its scene. No Vulkan here, so
// tests/test_photo_camera.cpp runs without a device.
#pragma once

#include <array>
#include <cmath>
#include <optional>

namespace Vulkan::Photo {

/// The first pass reading the finished scene colour, before the exposure and the bloom.
inline constexpr unsigned long long SceneReader = 0x4f6cc41b;

/// The pause byte (runtime_wipeout_paused) is set in the pause menu and in photo mode; the game's
/// camera is one of photo mode's in photo mode only (runtime_wipeout_photo_open). Both together
/// open it, the end of the pause closes it. Shown() is false in the pause menu after it.
class Mode {
public:
    /// Once a frame, after its draws.
    void OnFrame(bool paused, bool photo_camera) noexcept {
        shown = paused && photo_camera;
        active = paused && (active || shown);
    }
    [[nodiscard]] bool Shown() const noexcept {
        return shown;
    }
    [[nodiscard]] bool Active() const noexcept {
        return active;
    }

private:
    bool shown = false;
    bool active = false;
};

using Vec3 = std::array<float, 3>;

[[nodiscard]] inline float Dot(const Vec3& a, const Vec3& b) noexcept {
    return a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
}

struct Camera {
    Vec3 position{}, right{}, up{}, forward{}; ///< world space, axes of unit length
    float scale_x{}, scale_y{};                ///< clip x and y per camera x and y
    float depth_scale{}, depth_offset{};       ///< depth = depth_scale + depth_offset / distance

    /// The viewport's part of the depth: stored = scale * (clip z / w) + offset.
    void ApplyViewport(float scale, float offset) noexcept {
        depth_scale = scale * depth_scale + offset;
        depth_offset *= scale;
    }

    /// The same but for rounding.
    [[nodiscard]] bool IsNear(const Camera& other) const noexcept {
        const auto within = [](const Vec3& a, const Vec3& b, float limit) {
            const Vec3 d{a[0] - b[0], a[1] - b[1], a[2] - b[2]};
            return Dot(d, d) < limit * limit;
        };
        return within(position, other.position, 2e-3f) && within(right, other.right, 2e-4f) &&
               within(up, other.up, 2e-4f) && std::abs(scale_x - other.scale_x) < 1e-3f;
    }

    /// Around its forward axis in degrees, 0 with a level horizon.
    [[nodiscard]] float Roll() const noexcept {
        return std::atan2(right[1], up[1]) * 57.29578f;
    }

    /// (right, up, forward) from the camera to a world position, and back.
    [[nodiscard]] Vec3 ToView(const Vec3& world) const noexcept {
        const Vec3 d{world[0] - position[0], world[1] - position[1], world[2] - position[2]};
        return {Dot(d, right), Dot(d, up), Dot(d, forward)};
    }
    [[nodiscard]] Vec3 ToWorld(const Vec3& view) const noexcept {
        Vec3 out = position;
        for (int i = 0; i < 3; ++i) {
            out[i] += right[i] * view[0] + up[i] * view[1] + forward[i] * view[2];
        }
        return out;
    }
};

/// The scene's vertex constants with the camera: 272 bytes in buffer 0, world to clip at float 16.
inline constexpr unsigned CameraBufferSize = 272;
inline constexpr unsigned CameraBufferOffset = 16;

/// The camera of a world to clip matrix for row vectors (clip = [world 1] * m), its depth before
/// the viewport. Nothing when `m` is not a perspective camera with a unit forward axis and square,
/// centred axes.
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
    camera.scale_x = nx;
    camera.scale_y = ny;
    camera.depth_scale = Dot(z, w) / Dot(w, w);
    camera.depth_offset = m[14] - camera.depth_scale * m[15];
    if (!(camera.depth_offset < 0.0f)) {
        return std::nullopt; // depth must grow with the distance
    }
    for (int i = 0; i < 3; ++i) {
        camera.position[i] = -(camera.right[i] * m[12] / nx + camera.up[i] * m[13] / ny +
                               camera.forward[i] * m[15]);
    }
    return camera;
}

} // namespace Vulkan::Photo
