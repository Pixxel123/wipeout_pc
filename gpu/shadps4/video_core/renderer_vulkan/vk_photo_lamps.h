// SPDX-License-Identifier: GPL-2.0-or-later
// wipeout: the lamps of photo mode, and what casts their shadows. No Vulkan here, so
// tests/test_photo_page.cpp runs without a device.
#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <vector>

#include "video_core/renderer_vulkan/vk_photo_camera.h"
#include "video_core/renderer_vulkan/vk_photo_path.h"

namespace Vulkan::Photo {

inline constexpr int MaxLamps = 8;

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
    /// Light painting: how it stands in each step of its way.
    struct Pose {
        std::array<float, 3> position{}, direction{}, half_width{}, half_height{};
        bool operator==(const Pose&) const = default;
    };
    bool paints = false;
    std::array<Pose, PathSteps> way{};
    float pivot = 0.0f; ///< where a bar is held on its way: 0 its middle, 1 the end half_width points away from
    int segments = 1; ///< the parts of a bar of light paint, with dark lines between them
    std::array<float, 3> streak{}; ///< the light it leaves in the air on it
    /// A bar of light paint: the same for the half of it that half_width points along.
    std::array<float, 3> end_color{}, end_streak{};
    bool operator==(const Lamp&) const = default;
};

struct Lighting {
    std::array<Lamp, MaxLamps> lamps{};
    int count = 0;
    float scene = 1.0f; ///< level of the game's own light
    float engine = 1.0f; ///< and of the flames of the ships, whatever that is
    bool operator==(const Lighting&) const = default;

    [[nodiscard]] bool CastsShadows() const noexcept {
        return std::any_of(lamps.begin(), lamps.begin() + count,
                           [](const Lamp& lamp) { return lamp.shadows; });
    }
    /// The scene is never quite black, so that what the game draws brighter can still be told from it.
    [[nodiscard]] float SceneLevel() const noexcept {
        return std::max(scene, 1.0f / 1024.0f);
    }
    /// How much brighter the game is to draw the engines' light, which the scene's level then dims unless it
    /// comes `after_lamps`.
    [[nodiscard]] float EngineLevel(bool after_lamps) const noexcept {
        return after_lamps ? engine : engine / SceneLevel();
    }
    /// Whether the lamps' pass is needed.
    [[nodiscard]] bool Changes() const noexcept {
        return count > 0 || scene != 1.0f;
    }
};

inline constexpr float HalfDegree = 0.00872665f; ///< beams are given in degrees across

/// A lamp as the page shows it.
struct Light {
    enum Type : int { Stage, Bulb, Softbox, RingLight, Bar, Paint, Types };

    int type = Stage;
    Vec3 position{};           ///< world space
    Vec3 direction{0, 0, 1};   ///< a bulb has none
    bool visible = true;
    int brightness = 35;       ///< percent
    int inner = 20, outer = 60; ///< the beam's width in degrees
    int hue = 0;         ///< degrees
    int saturation = 0;  ///< percent
    static constexpr int Farthest = 50, Largest = 60;
    int range = 25;
    int size = 6;     ///< across it in tenths of a metre, or a bar's length
    int turned = 0;   ///< softbox and bar, degrees around where they point
    bool shadows = true;
    int lights = Lamp::Everything;
    /// Of light paint, kept while the light is of another type. The lamp stands at what is chosen of it.
    Path path;
    int streak = 35; ///< percent
    bool brush_bar = false; ///< it is painted with a light bar, not with a bulb
    int twist = 0;          ///< the bar on its way, in quarter turns
    bool pivot_end = false; ///< the bar turns around its end, not around its middle
    int segments = 1;       ///< the parts of the bar, with dark lines between them
    int end_hue = 0;        ///< of the bar's other half, degrees on from its hue

    [[nodiscard]] static const char* Name(int type) noexcept {
        constexpr std::array Names{"STAGE LIGHT", "BULB", "SOFTBOX", "RING LIGHT", "LIGHT BAR", "LIGHT PAINT"};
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
    /// The type of its lamp.
    [[nodiscard]] int LampType() const noexcept {
        return type != Paint ? type : brush_bar ? Bar : Bulb;
    }
    void MoveTo(const Vec3& place) {
        if (type == Paint) {
            path.MoveTo(place);
            Stand();
        } else {
            position = place;
        }
    }
    void PointTo(const Vec3& way) {
        direction = way;
        if (type == Paint && brush_bar) {
            path.Aim(way);
        }
    }
    /// To the chosen place of its path.
    void Stand() noexcept {
        const auto at = path.Stand();
        position = at.position;
        direction = at.direction;
    }
    [[nodiscard]] bool HasBeam() const noexcept {
        return type == Stage || type == RingLight;
    }
    [[nodiscard]] bool IsPanel() const noexcept {
        return type == Softbox || LampType() == Bar;
    }
    /// Half as wide and high as its panel or ring is, in metres.
    [[nodiscard]] std::array<float, 2> Half() const noexcept {
        return {float(size) / 20, LampType() == Bar ? 0.05f : float(size) / 20};
    }
    /// Its own right and up. `turn`: as its panel is turned.
    [[nodiscard]] std::array<Vec3, 2> Axes(bool turn) const noexcept {
        const Vec3 f = LampType() == Bulb ? Vec3{0, 0, 1} : direction;
        const float flat = std::max(std::sqrt(f[0] * f[0] + f[2] * f[2]), 1e-4f);
        const Vec3 r{f[2] / flat, 0, -f[0] / flat};
        const Vec3 u{f[1] * r[2], f[2] * r[0] - f[0] * r[2], -f[1] * r[0]};
        const float angle = turn ? float(turned) * 2 * HalfDegree : 0.0f;
        const float c = std::cos(angle), s = std::sin(angle);
        return {Vec3{r[0] * c + u[0] * s, r[1] * c + u[1] * s, r[2] * c + u[2] * s},
                Vec3{u[0] * c - r[0] * s, u[1] * c - r[1] * s, u[2] * c - r[2] * s}};
    }
    /// The colour as the screen shows it, some degrees on from its hue.
    [[nodiscard]] Vec3 Tint(int on = 0) const noexcept {
        Vec3 out;
        for (int i = 0; i < 3; ++i) {
            const float at = std::fmod(float(hue + on) / 60.0f + (i == 0 ? 0.0f : i == 1 ? 4.0f : 2.0f), 6.0f);
            const float full = std::clamp(std::abs(at - 3.0f) - 1.0f, 0.0f, 1.0f);
            out[i] = 1.0f + (full - 1.0f) * float(saturation) / 100.0f;
        }
        return out;
    }
    [[nodiscard]] Lamp ToLamp() const {
        const float level = float(brightness) / 100.0f;
        const Vec3 tint = Tint(), end_tint = Tint(brush_bar ? end_hue : 0);
        Lamp lamp;
        lamp.position = position;
        for (int i = 0; i < 3; ++i) {
            // Added to linear light: as it is, a pale tint would be much paler than the page shows.
            const auto linear = [](float v) {
                return v <= 0.04045f ? v / 12.92f : std::pow((v + 0.055f) / 1.055f, 2.4f);
            };
            lamp.color[i] = 70.0f * level * level * linear(tint[i]);
            if (type == Paint) {
                lamp.end_color[i] = 70.0f * level * level * linear(end_tint[i]);
                lamp.streak[i] = 12.0f * float(streak * streak) / 1e4f * linear(tint[i]);
                lamp.end_streak[i] = 12.0f * float(streak * streak) / 1e4f * linear(end_tint[i]);
            }
        }
        lamp.range = float(range);
        lamp.shadows = shadows;
        lamp.lights = lights;
        if (type == Stage || LampType() == Bulb) {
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
        if (type == Paint) {
            lamp.paints = true;
            lamp.segments = brush_bar ? segments : 1;
            lamp.pivot = brush_bar && pivot_end ? 1.0f : 0.0f;
            const auto steps = path.Steps();
            Light at;
            at.type = LampType();
            at.size = size;
            Vec3 along = Axes(false)[0]; // the way of the path, level
            for (int i = 0; i < PathSteps; ++i) {
                at.position = steps[i].position;
                at.direction = steps[i].direction;
                const float degrees = float(turned) + float(twist * 90 * i) / (PathSteps - 1);
                at.turned = int(degrees);
                const Lamp there = at.ToLamp();
                lamp.way[i] = {there.position, there.direction, there.half_width, there.half_height};
                if (brush_bar) { // Its light goes to the ship, but the bar itself does not tilt towards it.
                    Vec3 step = Plus(steps[std::min(i + 1, PathSteps - 1)].position, steps[std::max(i - 1, 0)].position, -1.0f);
                    step[1] = 0;
                    along = Length(step) > 1e-3f ? Unit(step) : along;
                    const float angle = degrees * 2 * HalfDegree, half = Half()[0];
                    lamp.way[i].half_width = Plus(Plus({}, along, std::cos(angle) * half), {0, 1, 0}, std::sin(angle) * half);
                }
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

/// The colour of the place on the lamp that shines in a frame, from OnLamp; of its middle: both halves'.
[[nodiscard]] inline Vec3 ColorOf(const Lamp& lamp, const Vec3& place) noexcept {
    const float along = Dot(place, lamp.half_width);
    if (!lamp.paints || along < 0.0f) {
        return lamp.color;
    }
    return Mix(lamp.color, lamp.end_color, along > 0.0f ? 1.0f : 0.5f);
}

/// The lamp in a frame of the photo, all of which together have it on its whole way.
[[nodiscard]] inline Lamp OnPath(Lamp lamp, int frame, int all) noexcept {
    if (lamp.paints && all > 0) {
        const auto& pose = lamp.way[std::max(frame, 0) % all * PathSteps / all];
        lamp.position = Plus(pose.position, pose.half_width, lamp.pivot);
        lamp.direction = pose.direction;
        lamp.half_width = pose.half_width;
        lamp.half_height = pose.half_height;
    }
    return lamp;
}

/// The lamp when the camera has gone from `rest` to `now` in the shutter time and has taken it along, as a
/// lamp on the ship. Not its way: that is over once OnPath has its place.
[[nodiscard]] inline Lamp TakenAlong(Lamp lamp, const Camera& rest, const Camera& now) noexcept {
    const auto turned = [&](const Vec3& v) {
        const Vec3 from{Dot(v, rest.right), Dot(v, rest.up), Dot(v, rest.forward)};
        return Vec3{now.right[0] * from[0] + now.up[0] * from[1] + now.forward[0] * from[2],
                    now.right[1] * from[0] + now.up[1] * from[1] + now.forward[1] * from[2],
                    now.right[2] * from[0] + now.up[2] * from[1] + now.forward[2] * from[2]};
    };
    lamp.position = now.ToWorld(rest.ToView(lamp.position));
    lamp.direction = turned(lamp.direction);
    lamp.half_width = turned(lamp.half_width);
    lamp.half_height = turned(lamp.half_height);
    return lamp;
}

/// A line that glows.
struct Tube {
    Vec3 from{}, to{};
    float radius = 0;
};
inline constexpr int StreakParts = 4; ///< of a streak from one step to the next
inline constexpr float BarRadius = 0.02f; ///< as in photo_streak.comp
inline constexpr int MaxTubes = (PathSteps - 1) * StreakParts + 1;
/// What a lamp leaves in the air. A round one: the tubes of a band along its way. A bar: itself again
/// and again, with a sheet from each to the next. Its radius is then how far it is to the next, but no
/// less than that of the line where the bar starts and stops.
[[nodiscard]] inline std::vector<Tube> StreakOf(const Lamp& lamp) {
    std::vector<Tube> tubes;
    if (!lamp.paints) {
        return tubes;
    }
    const auto step = [&](int i) -> const Lamp::Pose& { return lamp.way[std::clamp(i, 0, PathSteps - 1)]; };
    const auto place = [&](int i) { // on a smooth curve through the steps
        const int n = i / StreakParts;
        const float t = float(i % StreakParts) / StreakParts;
        const Vec3 &a = step(n - 1).position, &b = step(n).position, &c = step(n + 1).position, &d = step(n + 2).position;
        Vec3 out;
        for (int k = 0; k < 3; ++k) {
            out[k] = b[k] + 0.5f * t * (c[k] - a[k] + t * (2 * a[k] - 5 * b[k] + 4 * c[k] - d[k] + t * (3 * (b[k] - c[k]) + d[k] - a[k])));
        }
        return out;
    };
    if (lamp.shape == Lamp::Ball) {
        for (int i = 1; i < MaxTubes; ++i) {
            tubes.push_back({place(i - 1), place(i), lamp.size * 0.5f});
        }
        return tubes;
    }
    const float half = Length(lamp.half_width);
    for (int i = 0; i < MaxTubes; ++i) {
        const int n = i / StreakParts;
        const Vec3 along = Unit(Mix(step(n).half_width, step(n + 1).half_width, float(i % StreakParts) / StreakParts));
        tubes.push_back({Plus(place(i), along, half * (lamp.pivot - 1.0f)), Plus(place(i), along, half * (lamp.pivot + 1.0f)), BarRadius});
        if (i > 0) {
            Tube& last = tubes[i - 1];
            last.radius = std::max({BarRadius, Length(Plus(tubes[i].from, last.from, -1.0f)), Length(Plus(tubes[i].to, last.to, -1.0f))});
        }
    }
    return tubes;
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
