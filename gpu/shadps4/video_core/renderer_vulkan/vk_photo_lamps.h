// SPDX-License-Identifier: GPL-2.0-or-later
// wipeout: the lamps of photo mode, and what casts their shadows. No Vulkan here, so
// tests/test_photo_page.cpp runs without a device.
#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <optional>
#include <tuple>
#include <utility>

#include "video_core/renderer_vulkan/vk_photo_camera.h"

namespace Vulkan::Photo {

inline constexpr int MaxLamps = 5;

struct Lamp {
    enum Lights : int { Everything = 0, Ships = 1, Track = 2 };

    std::array<float, 3> position{}; ///< in the world
    std::array<float, 3> color{};
    float range = 12.0f;
    float size = 0.3f;  ///< its radius: soft shadows
    float shine = 0.5f; ///< of the surfaces that shine in the game, 1: polished paint
    int lights = Everything;
    bool shadows = true;
    /// A beam: where it points in the world, and the cosines at which it starts to fade and ends.
    /// As they are here it shines everywhere.
    std::array<float, 3> direction{0.0f, 0.0f, 1.0f};
    float inner = -2.0f, outer = -3.0f;
    /// A lamp that is no ball: from its middle to the end of its width and of its height, in the world.
    enum Shape : int { Ball, Panel, Ring };
    int shape = Ball;
    std::array<float, 3> half_width{}, half_height{};
    /// A lamp that sweeps: from its position, direction, width and height to those it starts with.
    std::array<std::array<float, 3>, 4> to_start{};
    bool operator==(const Lamp&) const = default;
};

struct Lighting {
    std::array<Lamp, MaxLamps> lamps{};
    int count = 0;
    float scene = 1.0f; ///< level of the game's own light
    bool operator==(const Lighting&) const = default;

    [[nodiscard]] bool CastsShadows() const noexcept {
        return std::any_of(lamps.begin(), lamps.begin() + count,
                           [](const Lamp& lamp) { return lamp.shadows; });
    }
    /// Whether the picture differs from the game's own.
    [[nodiscard]] bool Changes() const noexcept {
        return count > 0 || scene != 1.0f;
    }
};

inline constexpr float HalfDegree = 0.00872665f; ///< beams are given in degrees across

/// A lamp as the page shows it.
struct Light {
    enum Type : int { Stage, Bulb, Softbox, RingLight, Bar, Types };

    int type = Stage;
    Vec3 position{};           ///< world space
    Vec3 direction{0, 0, 1};   ///< a bulb has none
    bool visible = true;
    int brightness = 50;       ///< percent
    int inner = 20, outer = 60; ///< the beam's width in degrees
    int hue = 0;         ///< degrees
    int saturation = 0;  ///< percent
    static constexpr int Farthest = 50, Largest = 60;
    int range = 25;
    int size = 6;     ///< across it in tenths of a metre, or a bar's length
    int turned = 0;   ///< softbox and bar, degrees around where they point
    bool shadows = true;
    int lights = Lamp::Everything;
    /// Where its sweep starts and points there. It ends where the light is.
    std::optional<std::pair<Vec3, Vec3>> start;

    [[nodiscard]] static const char* Name(int type) noexcept {
        constexpr std::array Names{"STAGE LIGHT", "BULB", "SOFTBOX", "RING LIGHT", "LIGHT BAR"};
        return Names[type];
    }
    /// A new light of a type.
    [[nodiscard]] static Light Standard(int type) noexcept {
        Light light;
        light.type = type;
        if (type == Softbox) {
            light.size = 20;
        } else if (type == RingLight) {
            light.size = 20;
            light.inner = 10;
            light.outer = 41;
        } else if (type == Bar) {
            light.size = 30;
        }
        return light;
    }
    [[nodiscard]] bool HasBeam() const noexcept {
        return type == Stage || type == RingLight;
    }
    [[nodiscard]] bool IsPanel() const noexcept {
        return type == Softbox || type == Bar;
    }
    /// Half as wide and high as its panel or ring is, in metres.
    [[nodiscard]] std::array<float, 2> Half() const noexcept {
        return {float(size) / 20, type == Bar ? 0.05f : float(size) / 20};
    }
    /// Its own right and up. `turn`: as its panel is turned.
    [[nodiscard]] std::array<Vec3, 2> Axes(bool turn) const noexcept {
        const Vec3 f = type == Bulb ? Vec3{0, 0, 1} : direction;
        const float flat = std::max(std::sqrt(f[0] * f[0] + f[2] * f[2]), 1e-4f);
        const Vec3 r{f[2] / flat, 0, -f[0] / flat};
        const Vec3 u{f[1] * r[2], f[2] * r[0] - f[0] * r[2], -f[1] * r[0]};
        const float angle = turn ? float(turned) * 2 * HalfDegree : 0.0f;
        const float c = std::cos(angle), s = std::sin(angle);
        return {Vec3{r[0] * c + u[0] * s, r[1] * c + u[1] * s, r[2] * c + u[2] * s},
                Vec3{u[0] * c - r[0] * s, u[1] * c - r[1] * s, u[2] * c - r[2] * s}};
    }
    /// The colour as the screen shows it.
    [[nodiscard]] Vec3 Tint() const noexcept {
        Vec3 out;
        for (int i = 0; i < 3; ++i) {
            const float at = std::fmod(float(hue) / 60.0f + (i == 0 ? 0.0f : i == 1 ? 4.0f : 2.0f), 6.0f);
            const float full = std::clamp(std::abs(at - 3.0f) - 1.0f, 0.0f, 1.0f);
            out[i] = 1.0f + (full - 1.0f) * float(saturation) / 100.0f;
        }
        return out;
    }
    [[nodiscard]] Lamp ToLamp() const noexcept {
        const float level = float(brightness) / 100.0f;
        const Vec3 tint = Tint();
        Lamp lamp;
        lamp.position = position;
        for (int i = 0; i < 3; ++i) {
            // Added to linear light: as it is, a pale tint would be much paler than the page shows.
            const float linear = tint[i] <= 0.04045f ? tint[i] / 12.92f
                                                     : std::pow((tint[i] + 0.055f) / 1.055f, 2.4f);
            lamp.color[i] = 70.0f * level * level * linear;
        }
        lamp.range = float(range);
        lamp.shadows = shadows;
        lamp.lights = lights;
        if (type == Stage || type == Bulb) {
            lamp.size = float(size) / 20;
        } else {
            const auto half = Half();
            const auto axes = Axes(IsPanel());
            lamp.shape = IsPanel() ? Lamp::Panel : Lamp::Ring;
            for (int i = 0; i < 3; ++i) {
                lamp.half_width[i] = axes[0][i] * half[0];
                lamp.half_height[i] = axes[1][i] * half[1];
            }
        }
        if (IsPanel()) { // to its front, less and less to the sides
            lamp.direction = direction;
            lamp.inner = 1.0f;
            lamp.outer = 0.0f;
        } else if (HasBeam()) {
            const auto cosine = [](int width) { return std::cos(float(width) * HalfDegree); };
            lamp.direction = direction;
            lamp.outer = cosine(outer);
            lamp.inner = std::max(cosine(inner), lamp.outer + 1e-3f);
        }
        if (start) {
            Light first = *this;
            std::tie(first.position, first.direction) = *std::exchange(first.start, {});
            const Lamp from = first.ToLamp();
            for (int i = 0; i < 3; ++i) {
                lamp.to_start[0][i] = from.position[i] - lamp.position[i];
                lamp.to_start[1][i] = from.direction[i] - lamp.direction[i];
                lamp.to_start[2][i] = from.half_width[i] - lamp.half_width[i];
                lamp.to_start[3][i] = from.half_height[i] - lamp.half_height[i];
            }
        }
        return lamp;
    }
    /// Which way the beam turns, 1 or -1, for its end to go to the right on the screen: the other
    /// way when it points at the camera.
    [[nodiscard]] float TurnOnScreen(const Vec3& camera_right) const noexcept {
        return direction[2] * camera_right[0] - direction[0] * camera_right[2] < 0.0f ? -1.0f : 1.0f;
    }
    /// Turns the beam around the world's upright axis and up, in radians.
    void Aim(float around, float up) noexcept {
        const float yaw = std::atan2(direction[0], direction[2]) + around;
        const float pitch = std::clamp(std::asin(std::clamp(direction[1], -1.0f, 1.0f)) + up, -1.55f, 1.55f);
        direction = {std::sin(yaw) * std::cos(pitch), std::sin(pitch), std::cos(yaw) * std::cos(pitch)};
    }
};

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

/// From the lamp's middle to where it shines from in a frame of the photo: over them all, its shape.
[[nodiscard]] inline Vec3 OnLamp(const Lamp& lamp, int frame) noexcept {
    if (lamp.shape == Lamp::Ball) {
        const Vec3 inside = InsideLamp(frame);
        return {inside[0] * lamp.size, inside[1] * lamp.size, inside[2] * lamp.size};
    }
    const auto part = [n = float(std::max(frame, 0))](float start, float step) {
        return std::fmod(start + n * step, 1.0f);
    };
    float across = 2.0f * part(0.5f, 0.7548777f) - 1.0f, up = 2.0f * part(0.5f, 0.5698403f) - 1.0f;
    if (lamp.shape == Lamp::Ring) {
        const float angle = 6.2831853f * part(0.0f, 0.6180340f);
        across = std::cos(angle);
        up = std::sin(angle);
    }
    Vec3 out;
    for (int i = 0; i < 3; ++i) {
        out[i] = lamp.half_width[i] * across + lamp.half_height[i] * up;
    }
    return out;
}

/// The lamp as it is in a frame of the photo, which it sweeps through: over them all, light painting.
[[nodiscard]] inline Lamp OnSweep(Lamp lamp, int frame, int all) noexcept {
    if (lamp.to_start == Lamp{}.to_start || all < 1) {
        return lamp;
    }
    const float left = 1.0f - (float(std::max(frame, 0) % all) + 0.5f) / float(all);
    for (int i = 0; i < 3; ++i) {
        lamp.position[i] += lamp.to_start[0][i] * left;
        lamp.direction[i] += lamp.to_start[1][i] * left;
        lamp.half_width[i] += lamp.to_start[2][i] * left;
        lamp.half_height[i] += lamp.to_start[3][i] * left;
    }
    const float length = std::max(std::sqrt(Dot(lamp.direction, lamp.direction)), 1e-4f);
    for (float& v : lamp.direction) {
        v /= length;
    }
    return lamp;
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
