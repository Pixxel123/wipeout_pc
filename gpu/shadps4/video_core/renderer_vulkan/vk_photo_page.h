// SPDX-License-Identifier: GPL-2.0-or-later
// wipeout: the page the port draws in place of the game's photo mode list: its state, and what it
// does with the pad. No Vulkan here, so tests/test_photo_page.cpp runs without a device.
//
// The game's own list stays alive below the page. On the PHOTO MODE tab the page moves the game's
// selection along with its own, one press for each row, and the game changes its values itself.
// Every button the page uses is hidden from the game, and stays hidden until it is let go.
#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <optional>
#include <utility>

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

inline constexpr float HalfDegree = 0.00872665f; ///< beams are given in degrees across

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
        for (int i = 0; i < 3; ++i) {
            lamp.color[i] = 2000.0f * level * level * tint[i];
        }
        lamp.range = float(range);
        lamp.size = float(softness) / 10.0f;
        lamp.shadows = shadows;
        lamp.lights = lights;
        if (type == Stage) {
            const auto cosine = [](int width) { return std::cos(float(width) * HalfDegree); };
            lamp.direction = direction;
            lamp.outer = cosine(outer);
            lamp.inner = std::max(cosine(inner), lamp.outer + 1e-3f);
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

/// The settings of the game's own list.
struct GameSettings {
    enum Kind : int { Close, Track, Internal, Kinds };
    int camera = Close;
    bool hud = false, motion_blur = true, depth_of_field = true;
    int exposure = 50, shutter = 70, aperture = 40, focus = 5; ///< percent
    int row = -1; ///< selected in the game's own list, -1 when not known

    /// From what the game works with (runtime_wipeout_photo_settings).
    [[nodiscard]] static GameSettings From(const float (&values)[5], const int (&choices)[4]) noexcept {
        const auto percent = [](float part) {
            return int(std::lround(std::clamp(part, 0.0f, 1.0f) * 100.0f));
        };
        GameSettings out;
        out.camera = std::clamp(choices[0], 0, Kinds - 1);
        out.hud = choices[1] != 0;
        out.motion_blur = choices[2] != 0;
        out.depth_of_field = choices[3] != 0;
        out.exposure = percent((values[4] - 0.25f) / 1.5f);
        out.shutter = percent(values[3]);
        // From all the way open to closed, for each camera.
        constexpr float open_at[] = {7.5f, 2.0f, 2.25f}, closed_at[] = {0.5f, 0.1f, 0.4f};
        out.aperture = percent((values[0] - open_at[out.camera]) / (closed_at[out.camera] - open_at[out.camera]));
        // The distance grows evenly, and from the middle on with the third power as well.
        const auto distance = [](int p) {
            const float past = std::max(float(p - 50) / 50.0f, 0.0f);
            return 6.0f + 0.8f * float(p) + 900.0f * past * past * past;
        };
        for (out.focus = 0; out.focus < 100 && distance(out.focus) + 0.1f < values[1];) {
            ++out.focus;
        }
        return out;
    }
};

/// The race's last moments, in steps.
struct Past {
    static constexpr int Second = 30, Tap = 3; ///< steps
    int steps = 0; ///< there are to go back
    int shown = 0; ///< the race is now
};

class Page {
public:
    enum class Tab : int { Game, Lighting, Rewind, Tabs };
    /// The game's rows, then the page's own.
    enum GameRow : int {
        CameraKind, Hud, Exposure, MotionBlur, Shutter, DepthOfField, Aperture, Focus, Ship, Roll, GameRows
    };
    enum ListRow : int { FirstSlot = 0, SceneLight = FirstSlot + MaxLamps, ListRows };
    enum LightRow : int {
        Type, Visibility, Brightness, InnerBeam, OuterBeam, Hue, Saturation, Range, Softness, Shadows,
        Lights, LightRows
    };
    /// The game leaves out the rows of what is switched off.
    [[nodiscard]] static bool HasRow(const GameSettings& game, int row) noexcept {
        return row == Shutter                      ? game.motion_blur
               : row == Aperture || row == Focus ? game.depth_of_field
                                                 : row != Roll || game.camera != GameSettings::Internal;
    }
    /// A bulb has no beam.
    [[nodiscard]] static bool HasRow(const Light& light, int row) noexcept {
        return light.type == Light::Stage || (row != InnerBeam && row != OuterBeam);
    }

    /// For each sample of the pad: takes what is the page's and leaves the game the rest.
    /// `photo`: photo mode is open. `camera`: the last frame's.
    void OnPad(Pad& pad, std::uint64_t time_us, bool photo, const std::optional<Camera>& camera,
               const GameSettings& game, const Past& past) {
        const Pad raw = pad;
        // Shown for a moment, as the camera here is a few frames old.
        if (time_us > roll_until) {
            roll.reset();
        }
        const float seconds =
            last_time && time_us > last_time ? std::min(float(time_us - last_time) / 1e6f, 0.05f) : 0;
        last_time = time_us;
        std::uint32_t pressed = Pressed(raw.buttons, time_us);
        // The page takes the buttons that leave photo mode, so it stays without a sign of it.
        photo |= open && tab != Tab::Game;
        if (!photo) {
            open = false;
            reopen_at = 0;
            game_row = at_row = 0; // where the game's list starts, too
            back = 0;
            leave = 0;
            photo_due = false;
        } else if (!open && time_us >= reopen_at) {
            open = true;
            tab = Tab::Game;
            slot = -1;
            bare = false;
            pressed = 0;
        }
        // The race has to be in the present before the game goes on with it.
        if (open && (back || past.shown) && (pressed & (Options | Circle)) && !bare && tab == Tab::Game) {
            leave = pressed & Options ? Options : Circle;
            back = 0;
        }
        if (leave) {
            pressed = 0;
            if (!past.shown && Pulse(leave, time_us)) {
                if (leave == Circle) {
                    open = false;
                    reopen_at = time_us + 1'000'000;
                }
                leave = 0;
            }
        }
        if (open) {
            if ((pressed & Cross) && (bare || tab != Tab::Lighting)) {
                photo_due = true;
                pressed &= ~Cross;
            }
            if (pressed & Triangle) {
                bare = !bare;
            } else if (bare) {
                bare = !(pressed & Circle);
                pressed = 0;
            }
            if (pressed & L3) {
                Pulse(Triangle, time_us); // the game's RESET CAMERA
                roll.reset();
            }
            if (slot >= 0) {
                OnLight(pressed, raw, seconds, camera);
            } else if (tab == Tab::Lighting) {
                OnList(pressed, camera);
            } else if (tab == Tab::Rewind) {
                OnRewind(pressed, raw, seconds, past);
            } else {
                OnGame(pressed, time_us, camera, game);
            }
            Follow(time_us, game);
        }
        Hide(pad, raw, game);
        if (time_us < pulse_until) {
            pad.buttons |= pulse;
        }
    }

    /// A photo is being taken, and nothing is for the page or the game. What is held then is no
    /// press afterwards.
    void Ignore(std::uint32_t buttons) noexcept {
        last_buttons = buttons;
        hidden |= buttons;
        pulse_until = 0;
    }

    [[nodiscard]] bool Open() const noexcept {
        return open;
    }
    [[nodiscard]] Tab CurrentTab() const noexcept {
        return tab;
    }
    /// Hidden with Triangle: nothing of it shows, nor of the game's menu.
    [[nodiscard]] bool Bare() const noexcept {
        return bare;
    }
    /// The row of the game's list, the slot list or the open light.
    [[nodiscard]] int Row() const noexcept {
        return slot >= 0 ? light_row : tab == Tab::Game ? game_row : list_row;
    }
    /// The roll in degrees the camera is to have, while it is new.
    [[nodiscard]] std::optional<int> WantedRoll() const noexcept {
        return roll;
    }
    /// Whether a photo is to be taken, once for each press of Cross.
    [[nodiscard]] bool TakePhoto() noexcept {
        return std::exchange(takes_photo, false);
    }
    /// How many steps back the race is to be.
    [[nodiscard]] int Back() const noexcept {
        return back;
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
            repeats = 0;
        } else if (held && now >= repeat_at) {
            pressed |= held;
            repeat_at = now + 70'000;
            ++repeats;
        }
        return pressed;
    }

    /// Brings the game's selection to the page's with presses, until the game has it there: it can
    /// miss some. It is on the first row for the page's own ones. With FOCUS selected the game draws
    /// a red line where the picture is sharp; that is for setting it, not for photos, the bare
    /// picture and the other tabs.
    void Follow(std::uint64_t now, const GameSettings& game) noexcept {
        if (photo_due || takes_photo) {
            parked_until = now + 300'000;
        }
        const bool parked = game_row == Focus && (tab != Tab::Game || bare || now < parked_until);
        const int wanted = game_row >= Ship || parked ? int(CameraKind) : game_row;
        if (game.row >= 0 && now >= arrives_at) {
            at_row = game.row;
        }
        if (at_row != wanted) {
            const auto steps = [&](std::uint32_t way) {
                int row = at_row, count = 0;
                do {
                    NextOfGame(row, way, game);
                } while (++count < Ship && row != wanted);
                return count;
            };
            const std::uint32_t way = steps(Down) <= steps(Up) ? Down : Up;
            if (Pulse(way, now)) {
                NextOfGame(at_row, way, game);
                arrives_at = now + 200'000;
            }
            settled_at = now + 200'000;
        }
        if (photo_due && at_row == wanted && now >= settled_at) {
            photo_due = false;
            takes_photo = true;
        }
    }
    static void NextOfGame(int& row, std::uint32_t way, const GameSettings& game) noexcept {
        do {
            Step(row, way, Ship);
        } while (!HasRow(game, row));
    }

    /// One short press for the game. False while the last one is on its way.
    bool Pulse(std::uint32_t button, std::uint64_t now) noexcept {
        if (now < pulse_next) {
            return false;
        }
        pulse = button;
        pulse_until = now + 50'000;
        pulse_next = now + 100'000;
        return true;
    }

    void SwitchTab(Tab to) noexcept {
        tab = to;
        roll.reset();
    }

    bool NextTab(std::uint32_t pressed) noexcept {
        if (!(pressed & (L1 | R1))) {
            return false;
        }
        constexpr int count = int(Tab::Tabs);
        SwitchTab(Tab((int(tab) + (pressed & R1 ? 1 : count - 1)) % count));
        return true;
    }

    /// Left and right by a step, up and down by a second. The moment stays on the other tabs.
    /// A tap goes a tenth of a second; held, the race plays as fast as it was, either way.
    void OnRewind(std::uint32_t pressed, const Pad& raw, float seconds, const Past& past) {
        if (NextTab(pressed)) {
            return;
        }
        if (pressed & Circle) {
            SwitchTab(Tab::Game);
            return;
        }
        const int second = (pressed & Up ? 1 : 0) - (pressed & Down ? 1 : 0);
        int steps = Side(pressed) * Past::Tap;
        const int playing = repeats ? Side(raw.buttons) : 0;
        played = playing ? played + float(playing) * seconds * Past::Second : 0;
        if (playing) {
            steps = int(played);
            played -= float(steps);
        }
        back = pressed & Square ? 0 : std::clamp(back - steps - second * Past::Second, 0, past.steps);
    }

    void OnGame(std::uint32_t pressed, std::uint64_t now, const std::optional<Camera>& camera,
                const GameSettings& game) {
        if (NextTab(pressed)) {
            return;
        }
        if (pressed & Circle) { // the game leaves photo mode
            open = false;
            reopen_at = now + 1'000'000;
            return;
        }
        if (pressed & (Up | Down)) {
            do {
                Step(game_row, pressed, GameRows);
            } while (!HasRow(game, game_row));
        }
        const int side = Side(pressed);
        if (side && game_row == Ship) {
            Pulse(side < 0 ? L1 : R1, now); // the game's SELECT SHIP
        } else if (side && game_row == Roll && camera) {
            int degrees = ShownRoll(camera) + side * (repeats > 12 ? 5 : 1);
            degrees += degrees <= -180 ? 360 : degrees > 180 ? -360 : 0;
            roll = degrees;
            roll_until = now + 500'000;
        }
    }

    void OnList(std::uint32_t pressed, const std::optional<Camera>& camera) {
        if (NextTab(pressed)) {
            return;
        }
        if (pressed & Circle) {
            SwitchTab(Tab::Game);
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
        const bool restore = (pressed & Square) && !moves_camera; // the camera pans with it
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
                const float side_way = Axis(raw.right_x);
                // Kept while the stick is held, so that the beam can go all the way around.
                if (side_way == 0.0f) {
                    turn_way = light.TurnOnScreen(camera->right);
                }
                light.Aim(turn_way * side_way * 1.5f * seconds, -Axis(raw.right_y) * 1.5f * seconds);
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

    void Hide(Pad& pad, const Pad& raw, const GameSettings& game) noexcept {
        std::uint32_t mask = 0;
        if (open && tab == Tab::Game) {
            mask = Up | Down | L1 | R1 | L3 | Triangle | Cross;
            mask |= back || leave ? Options | Circle : 0;
            mask |= bare                         ? Left | Right | Circle
                    : game_row != (game.row >= 0 ? game.row : at_row) ? Left | Right // another row's
                                                                      : 0;
        } else if (open) {
            mask = slot < 0 ? All & ~(L2 | R2 | R3) : moves_camera ? All & ~(L2 | R2 | Square) : All;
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
    bool bare = false, takes_photo = false;
    Tab tab = Tab::Game;
    int game_row = CameraKind; ///< selected on the page
    int at_row = CameraKind;   ///< and in the game, with the presses that are on their way
    int list_row = FirstSlot, light_row = Brightness, slot = -1;
    bool moves_camera = false;
    float turn_way = 1; ///< of the light's aim, see TurnOnScreen
    std::array<std::optional<Light>, MaxLamps> slots{};
    int scene = 100; ///< percent
    int back = 0;            ///< steps into the past
    std::uint32_t leave = 0; ///< pressed there, the game gets it in the present
    bool photo_due = false;  ///< once the game has left FOCUS
    std::uint64_t parked_until = 0, settled_at = 0, arrives_at = 0;
    std::optional<int> roll;
    std::uint64_t roll_until = 0;
    std::uint32_t last_buttons = 0, hidden = 0, pulse = 0;
    int repeats = 0;
    float played = 0; ///< parts of a step, while the race plays
    bool hide_l2 = false, hide_r2 = false;
    std::uint64_t last_time = 0, repeat_at = 0, reopen_at = 0, pulse_until = 0, pulse_next = 0;
};

} // namespace Vulkan::Photo
