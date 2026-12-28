// SPDX-License-Identifier: GPL-2.0-or-later
// wipeout: the lighting page the port adds to the game's photo mode: its state, and what it does
// with the pad. No Vulkan here, so tests/test_photo_page.cpp runs without a device.
//
// The game's own list stays alive below the page, so every button the page uses is hidden from the
// game, and stays hidden until it is let go.
#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <optional>

#include "video_core/renderer_vulkan/vk_photo_camera.h"
#include "video_core/renderer_vulkan/vk_photo_lamps.h"

namespace Vulkan::Photo {

/// The buttons as the game reads them (src/runtime_pad.c).
enum Button : std::uint32_t {
    L3 = 0x2, R3 = 0x4, Options = 0x8, Up = 0x10, Right = 0x20, Down = 0x40, Left = 0x80,
    L2 = 0x100, R2 = 0x200, L1 = 0x400, R1 = 0x800, Triangle = 0x1000, Circle = 0x2000,
    Cross = 0x4000, Square = 0x8000,
};

struct Pad {
    std::uint32_t buttons = 0;
    std::uint8_t left_x = 128, left_y = 128, right_x = 128, right_y = 128, l2 = 0, r2 = 0;
    bool operator==(const Pad&) const = default;
};

/// A lamp as the page shows it.
struct Light {
    enum Type : int { Stage, Bulb, Types };

    int type = Stage;
    Vec3 position{};           ///< world space
    Vec3 direction{0, 0, 1};   ///< of a stage light's beam
    bool visible = true;
    int brightness = 50;       ///< percent
    int inner = 20, outer = 60; ///< the beam's width in degrees
    int hue = 0;         ///< degrees
    int saturation = 0;  ///< percent
    int range = 30;
    int softness = 3; ///< the lamp's radius in tenths
    bool shadows = true;
    int lights = Lamp::Everything;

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
        lamp.place = Lamp::World;
        for (int i = 0; i < 3; ++i) {
            lamp.color[i] = 2000.0f * level * level * tint[i];
        }
        lamp.range = float(range);
        lamp.size = float(softness) / 10.0f;
        lamp.shadows = shadows;
        lamp.lights = lights;
        if (type == Stage) {
            const auto cosine = [](int width) { return std::cos(float(width) * 0.00872665f); };
            lamp.direction = direction;
            lamp.outer = cosine(outer);
            lamp.inner = std::max(cosine(inner), lamp.outer + 1e-3f);
        }
        return lamp;
    }
    /// Turns the beam to the right and up, in radians.
    void Aim(float right, float up) noexcept {
        const float yaw = std::atan2(direction[0], direction[2]) + right;
        const float pitch = std::clamp(std::asin(std::clamp(direction[1], -1.0f, 1.0f)) + up, -1.55f, 1.55f);
        direction = {std::sin(yaw) * std::cos(pitch), std::sin(pitch), std::cos(yaw) * std::cos(pitch)};
    }
};

class Page {
public:
    enum class Tab : int { Game, Camera, Lighting };
    static constexpr int Tabs = 3;
    enum CameraRow : int { Ship, Roll, CameraRows };
    enum ListRow : int { FirstSlot = 0, SceneLight = FirstSlot + MaxLamps, ListRows };
    enum LightRow : int {
        Type, Visibility, Brightness, InnerBeam, OuterBeam, Hue, Saturation, Range, Softness, Shadows,
        Lights, LightRows
    };
    /// A bulb has no beam.
    [[nodiscard]] static bool HasRow(const Light& light, int row) noexcept {
        return light.type == Light::Stage || (row != InnerBeam && row != OuterBeam);
    }

    /// For each sample of the pad: takes what is the page's and leaves the game the rest.
    /// `photo`: photo mode is open. `camera`: the last frame's.
    void OnPad(Pad& pad, std::uint64_t time_us, bool photo, const std::optional<Camera>& camera) {
        const Pad raw = pad;
        const float seconds =
            last_time && time_us > last_time ? std::min(float(time_us - last_time) / 1e6f, 0.05f) : 0;
        last_time = time_us;
        // Held for a moment, as the camera here is a few frames old.
        if (roll && time_us > roll_until) {
            roll.reset();
        }
        const std::uint32_t pressed = Pressed(raw.buttons, time_us);
        // The page takes the buttons that leave photo mode, so it stays without a sign of it.
        photo |= open && tab != Tab::Game;
        if (!photo) {
            open = false;
        } else if (pressed & Options) {
            open = !open;
            tab = Tab::Lighting;
            slot = -1;
            moves_camera = false;
        } else if (open) {
            if (slot >= 0) {
                OnLight(pressed, raw, seconds, camera);
            } else {
                OnList(pressed, time_us, camera);
            }
        }
        Hide(pad, raw, photo);
        if (time_us < ship_until) {
            pad.buttons |= ship_button; // the game's SELECT SHIP
        }
    }

    [[nodiscard]] bool Open() const noexcept {
        return open;
    }
    [[nodiscard]] Tab CurrentTab() const noexcept {
        return tab;
    }
    /// The row of the camera tab, the slot list or the open light.
    [[nodiscard]] int Row() const noexcept {
        return slot >= 0 ? light_row : tab == Tab::Camera ? camera_row : list_row;
    }
    /// The camera's roll in degrees that is still to be set.
    [[nodiscard]] std::optional<int> WantedRoll() const noexcept {
        return roll;
    }
    [[nodiscard]] int ShownRoll(const std::optional<Camera>& camera) const noexcept {
        return roll ? *roll : camera ? int(std::lround(camera->Roll())) : 0;
    }
    /// The open light, -1 for the list.
    [[nodiscard]] int Slot() const noexcept {
        return slot;
    }
    [[nodiscard]] bool MovesCamera() const noexcept {
        return moves_camera;
    }
    [[nodiscard]] const std::array<std::optional<Light>, MaxLamps>& Slots() const noexcept {
        return slots;
    }
    [[nodiscard]] int Scene() const noexcept {
        return scene;
    }
    [[nodiscard]] Lighting ToLighting() const noexcept {
        Lighting out;
        for (const auto& light : slots) {
            if (light && light->visible) {
                out.lamps[out.count++] = light->ToLamp();
            }
        }
        out.scene = float(scene) / 100.0f;
        return out;
    }
    /// The pause ended: the lamps belong to its moment.
    void Clear() noexcept {
        *this = {};
    }

private:
    static constexpr std::uint32_t Directions = Up | Down | Left | Right;
    static constexpr std::uint32_t Faces = Triangle | Circle | Cross | Square;
    static constexpr std::uint32_t All = Directions | Faces | L1 | R1 | L2 | R2 | L3 | R3 | Options;

    /// New presses, and a held direction again and again.
    std::uint32_t Pressed(std::uint32_t buttons, std::uint64_t now) noexcept {
        std::uint32_t pressed = buttons & ~last_buttons;
        last_buttons = buttons;
        const std::uint32_t held = buttons & Directions;
        if (pressed & Directions) {
            repeat_at = now + 350'000;
        } else if (held && now >= repeat_at) {
            pressed |= held;
            repeat_at = now + 70'000;
        }
        return pressed;
    }

    void OnList(std::uint32_t pressed, std::uint64_t now, const std::optional<Camera>& camera) {
        if (pressed & (L1 | R1)) {
            tab = Tab((int(tab) + (pressed & R1 ? 1 : Tabs - 1)) % Tabs);
            return;
        }
        if (tab == Tab::Game) {
            open = !(pressed & Circle); // the game leaves photo mode
            return;
        }
        if (pressed & Circle) {
            open = false;
            return;
        }
        if (tab == Tab::Camera) {
            const int side = Side(pressed);
            Step(camera_row, pressed, CameraRows);
            if (camera_row == Roll) {
                if (camera && (side || (pressed & Square))) {
                    int degrees = pressed & Square ? 0 : ShownRoll(camera) + side;
                    degrees += degrees <= -180 ? 360 : degrees > 180 ? -360 : 0;
                    roll = degrees;
                    roll_until = now + 500'000;
                }
            } else if (side && now >= ship_next) {
                ship_button = side < 0 ? L1 : R1;
                ship_until = now + 50'000;
                ship_next = now + 100'000;
            }
            return;
        }
        Step(list_row, pressed, ListRows);
        if (list_row == SceneLight) {
            scene = pressed & Square ? 100 : std::clamp(scene + Side(pressed) * 5, 0, 200);
        } else {
            auto& light = slots[list_row - FirstSlot];
            if (pressed & Square) {
                light.reset();
            } else if ((pressed & Cross) && (light || camera)) {
                if (!light) {
                    // Beside the ship, towards it.
                    light.emplace().position = camera->ToWorld({3.0f, 2.0f, 6.0f});
                    Vec3 aim = camera->ToWorld({0.0f, -1.0f, 10.0f});
                    for (int i = 0; i < 3; ++i) {
                        aim[i] = (aim[i] - light->position[i]) / std::sqrt(34.0f);
                    }
                    light->direction = aim;
                }
                slot = list_row - FirstSlot;
                light_row = Type;
                moves_camera = false;
            }
        }
    }

    void OnLight(std::uint32_t pressed, const Pad& raw, float seconds,
                 const std::optional<Camera>& camera) {
        Light& light = *slots[slot];
        if (pressed & Circle) {
            slot = -1;
            return;
        }
        if (pressed & R1) {
            moves_camera = !moves_camera;
        }
        if (camera && (pressed & R3)) {
            light.position = camera->ToWorld({0.0f, 0.0f, Nearest});
            light.direction = camera->forward;
        }
        do {
            Step(light_row, pressed, LightRows);
        } while (!HasRow(light, light_row));
        const bool restore = pressed & Square;
        const int side = Side(pressed);
        const Light standard;
        const auto change = [&](int& value, int usual, int step, int low, int high) {
            value = restore ? usual : std::clamp(value + side * step, low, high);
        };
        const auto turn = [&](bool& value) {
            value = restore || (value != (side != 0 || (pressed & Cross)));
        };
        switch (light_row) {
        case Type:
            light.type = restore ? standard.type : (light.type + side + Light::Types) % Light::Types;
            break;
        case InnerBeam:
            change(light.inner, standard.inner, 5, 5, 140);
            light.outer = std::max(light.outer, light.inner);
            break;
        case OuterBeam:
            change(light.outer, standard.outer, 5, 5, 140);
            light.inner = std::min(light.inner, light.outer);
            break;
        case Visibility:
            turn(light.visible);
            break;
        case Brightness:
            change(light.brightness, standard.brightness, 5, 0, 100);
            break;
        case Hue:
            light.hue = restore ? standard.hue : (light.hue + side * 5 + 360) % 360;
            // A white lamp shows no hue.
            if (side && light.saturation == 0) {
                light.saturation = 100;
            }
            break;
        case Saturation:
            change(light.saturation, standard.saturation, 5, 0, 100);
            break;
        case Range:
            change(light.range, standard.range, 1, 1, 60);
            break;
        case Softness:
            change(light.softness, standard.softness, 1, 0, 20);
            break;
        case Shadows:
            turn(light.shadows);
            break;
        case Lights:
            light.lights = restore ? standard.lights : (light.lights + side + 3) % 3;
            break;
        }
        if (camera && !moves_camera) {
            Move(light, raw, seconds, *camera);
            if (light.type == Light::Stage) {
                light.Aim(Axis(raw.right_x) * 1.5f * seconds, -Axis(raw.right_y) * 1.5f * seconds);
            }
        }
    }

    /// As seen on the screen: the stick sideways and up, the triggers away and closer.
    static void Move(Light& light, const Pad& raw, float seconds, const Camera& camera) {
        const float x = Axis(raw.left_x), y = -Axis(raw.left_y);
        const float in = Trigger(raw.r2) - Trigger(raw.l2);
        if (x == 0.0f && y == 0.0f && in == 0.0f) {
            return;
        }
        Vec3 view = camera.ToView(light.position);
        const float distance = std::clamp(std::sqrt(Dot(view, view)), 2.0f, Farthest);
        view[0] += x * distance * 0.6f * seconds;
        view[1] += y * distance * 0.6f * seconds;
        const float before = std::sqrt(Dot(view, view));
        const float after =
            std::clamp(before + in * distance * seconds, Nearest, Farthest);
        for (float& v : view) {
            v *= before > 1e-3f ? after / before : 1.0f;
        }
        light.position = camera.ToWorld(view);
    }

    void Hide(Pad& pad, const Pad& raw, bool photo) noexcept {
        std::uint32_t mask = photo ? std::uint32_t(Options) : 0;
        if (open && tab == Tab::Game) {
            mask |= L1 | R1;
        } else if (open) {
            mask = slot < 0 ? All & ~(L2 | R2 | L3 | R3) : moves_camera ? All & ~(L2 | R2) : All;
        }
        hidden = (hidden | mask) & (raw.buttons | mask);
        pad.buttons &= ~hidden;
        // A trigger let go only a little is no button any more, but still turns the camera.
        const auto trigger = [&](std::uint8_t& value, std::uint32_t button, bool& hide) {
            hide = (mask & button) || (hide && value > 8);
            if (hide) {
                value = 0;
                pad.buttons &= ~button;
            }
        };
        trigger(pad.l2, L2, hide_l2);
        trigger(pad.r2, R2, hide_r2);
        if (open && slot >= 0 && !moves_camera) {
            // The game turns its camera with the left stick, and zooms with the right one. The
            // right one aims a stage light; a bulb leaves it for the camera.
            const bool bulb = slots[slot]->type == Light::Bulb;
            pad.left_x = bulb ? raw.right_x : 128;
            pad.left_y = bulb ? raw.right_y : 128;
            pad.right_x = pad.right_y = 128;
        }
    }

    static void Step(int& row, std::uint32_t pressed, int rows) noexcept {
        row = (row + (pressed & Down ? 1 : 0) - (pressed & Up ? 1 : 0) + rows) % rows;
    }
    [[nodiscard]] static int Side(std::uint32_t pressed) noexcept {
        return (pressed & Right ? 1 : 0) - (pressed & Left ? 1 : 0);
    }
    /// -1 to 1, squared so that a little is slow.
    [[nodiscard]] static float Axis(std::uint8_t value) noexcept {
        const float v = (float(value) - 128.0f) / 127.0f;
        const float part = std::clamp((std::abs(v) - 0.12f) / 0.88f, 0.0f, 1.0f);
        return std::copysign(part * part, v);
    }
    [[nodiscard]] static float Trigger(std::uint8_t value) noexcept {
        const float part = std::clamp((float(value) - 12.0f) / 243.0f, 0.0f, 1.0f);
        return part * part;
    }

    static constexpr float Nearest = 0.5f, Farthest = 60.0f;

    bool open = false;
    Tab tab = Tab::Lighting;
    int camera_row = Ship, list_row = FirstSlot, light_row = Brightness, slot = -1;
    bool moves_camera = false;
    std::array<std::optional<Light>, MaxLamps> slots{};
    int scene = 100; ///< percent
    std::optional<int> roll;
    std::uint64_t roll_until = 0;
    std::uint32_t last_buttons = 0, hidden = 0, ship_button = 0;
    bool hide_l2 = false, hide_r2 = false;
    std::uint64_t last_time = 0, repeat_at = 0, ship_until = 0, ship_next = 0;
};

} // namespace Vulkan::Photo
