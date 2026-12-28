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

/// The pause byte (runtime_wipeout_paused) is set in the pause menu and in photo mode; the lens
/// flare pass is drawn in photo mode only. Both together open it, the end of the pause closes it.
/// Shown() is false in the pause menu after photo mode, too: the flare is missing there.
class Mode {
public:
    static constexpr unsigned long long FlareShader = 0x38e15bc4;

    void OnPixelShader(unsigned long long hash) noexcept {
        flare |= hash == FlareShader;
    }
    /// Once a frame, after its draws.
    void OnFrame(bool paused) noexcept {
        active = paused && (active || flare);
        without_flare = flare ? 0 : without_flare + 1;
        flare = false;
    }
    [[nodiscard]] bool Shown() const noexcept {
        return active && without_flare < 10;
    }
    [[nodiscard]] bool Active() const noexcept {
        return active;
    }

private:
    bool flare = false;
    bool active = false;
    unsigned without_flare = 0; ///< frames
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
        const auto near = [](const Vec3& a, const Vec3& b, float limit) {
            const Vec3 d{a[0] - b[0], a[1] - b[1], a[2] - b[2]};
            return Dot(d, d) < limit * limit;
        };
        return near(position, other.position, 2e-3f) && near(right, other.right, 2e-4f) &&
               near(up, other.up, 2e-4f) && std::abs(scale_x - other.scale_x) < 1e-3f;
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

/// Where in a ball of radius 1 the lamp stands for a frame of the photo: the game blends its frames,
/// so a lamp moved through its own size gives soft shadows. The R3 sequence, started where the
/// 42 frames balance around the centre. The first is the centre itself, so a picture that keeps
/// starting again is steady.
[[nodiscard]] inline Vec3 InsideLamp(int frame) noexcept {
    if (frame <= 0) {
        return {};
    }
    const auto part = [frame](float start, float step) {
        return std::fmod(start + float(frame) * step, 1.0f);
    };
    const float radius = std::cbrt(part(0.25f, 0.8191725f));
    const float z = 1.0f - 2.0f * part(0.4f, 0.6710436f);
    const float angle = 6.2831853f * part(0.0f, 0.5497005f);
    const float flat = std::sqrt(1.0f - z * z);
    return {radius * flat * std::cos(angle), radius * flat * std::sin(angle), radius * z};
}

/// The vertex shaders of the game's sun shadow passes. All take the position from attribute 0.
inline constexpr unsigned long long WorldCaster = 0xc9bff4fc; ///< world space (it can bend them)
inline constexpr unsigned long long PlainCaster = 0x6395b93b; ///< world space
inline constexpr unsigned long long ModelCaster = 0x0a19d2ab; ///< a model matrix in buffer 0
inline constexpr unsigned ModelBufferSize = 64;

/// Model to world as the game stores it: the x, y and z axes and the position, four floats each.
using Model = std::array<float, 16>;
inline constexpr Model Unmoved{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};

/// Rows taking a vertex to the world's axes, measured from `origin`.
[[nodiscard]] inline std::array<std::array<float, 4>, 3> FromOrigin(const Vec3& origin,
                                                                   const Model& m) noexcept {
    std::array<std::array<float, 4>, 3> rows;
    for (int i = 0; i < 3; ++i) {
        rows[i] = {m[i], m[4 + i], m[8 + i], m[12 + i] - origin[i]};
    }
    return rows;
}

} // namespace Vulkan::Photo
