// SPDX-License-Identifier: GPL-2.0-or-later
// wipeout: the camera of the scene in the game's photo mode. No Vulkan here, so
// tests/test_photo_camera.cpp runs without a device.
#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <optional>

namespace Vulkan::Photo {

/// The first pass reading the finished scene colour, before the exposure and the bloom.
inline constexpr unsigned long long SceneReader = 0x4f6cc41b;

/// The draws of the engines' light, by the shader whose buffer 0 has how strong it is.
struct EngineDraw {
    unsigned long long shader;
    unsigned floats, scaled; ///< the size of the buffer; a bit for each of them that goes with the strength
    bool after_lamps;        ///< drawn after the lamps' pass, which dims the scene

    void Scale(float* constants, float level) const noexcept {
        for (unsigned i = 0; i < floats; ++i) {
            constants[i] *= scaled >> i & 1 ? level : 1.0f;
        }
    }
};
inline constexpr EngineDraw EngineDraws[]{
    {0x42e3831a, 12, 0x78, false},                                 // the flames
    {0x1a743e4e, 12, 0x74, false}, {0x8c5823be, 12, 0x74, false}, // the glow they start with
    {0xa47c9371, 20, 1 << 17, true},                               // the flare in the lens
};
[[nodiscard]] constexpr const EngineDraw* FindEngineDraw(unsigned long long shader) noexcept {
    for (const EngineDraw& draw : EngineDraws) {
        if (draw.shader == shader) {
            return &draw;
        }
    }
    return nullptr;
}

/// The pass that blurs the picture for the depth of field, and its constants: 16 bytes in buffer 0.
inline constexpr unsigned long long BlurPass = 0x5da8063a;
struct Blur {
    float strength{}, focus{}; ///< 0: none
    float beyond{}, before{};  ///< how far from the focus all is still sharp

    /// A distance that looks sharp but is a little before the focus, or the game's red line for it would
    /// be drawn all over what has it. 0: nothing is blurred.
    [[nodiscard]] float Sharp() const noexcept {
        return strength > 0 ? std::max(focus - before - 0.05f * focus / strength, 0.5f * focus) : 0.0f;
    }
};

using Vec3 = std::array<float, 3>;

[[nodiscard]] inline float Dot(const Vec3& a, const Vec3& b) noexcept {
    return a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
}

struct Camera {
    Vec3 position{}, right{}, up{}, forward{}; ///< world space, axes of unit length
    float scale_x{}, scale_y{};                ///< clip x and y per camera x and y
    float depth_scale{}, depth_offset{};       ///< depth = depth_scale + depth_offset / distance
    bool operator==(const Camera&) const = default;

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
/// centred axes, or a mirrored one: the game draws what water reflects with it.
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
    const Vec3 &r = camera.right, &u = camera.up;
    const Vec3 back{r[1] * u[2] - r[2] * u[1], r[2] * u[0] - r[0] * u[2], r[0] * u[1] - r[1] * u[0]};
    if (Dot(back, camera.forward) > 0.0f) {
        return std::nullopt;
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
