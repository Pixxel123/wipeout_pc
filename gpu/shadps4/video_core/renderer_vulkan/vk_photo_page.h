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
    Cross = 0x4000, Square = 0x8000, Touchpad = 0x100000,
};

struct Pad {
    std::uint32_t buttons = 0;
    std::uint8_t left_x = 128, left_y = 128, right_x = 128, right_y = 128, l2 = 0, r2 = 0;
    bool operator==(const Pad&) const = default;
};

/// The settings of the game's own list.
struct GameSettings {
    enum Kind : int { Close, Track, Internal, Kinds };
    int camera = Close;
    bool hud = false, motion_blur = true, depth_of_field = true;
    int exposure = 50, shutter = 70, aperture = 40, focus = 5; ///< percent, the shutter up to Page::LongestShutter
    int roll = 0; ///< degrees, from how the ship lies
    int row = -1; ///< selected in the game's own list, -1 when not known
    std::optional<Vec3> ship; ///< where the ship the camera looks at is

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
        out.shutter = int(std::lround(values[3] * 100.0f));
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
    enum class Tab : int { Game, Lighting, Effects, Rewind, Tabs };
    /// The game's rows, then the page's own.
    enum GameRow : int {
        CameraKind, Hud, Exposure, MotionBlur, Shutter, DepthOfField, Aperture, Focus, FocusGuide, Ship, Roll,
        GameRows,
        FirstOwn = FocusGuide
    };
    enum ListRow : int { FirstSlot = 0, SceneLight = FirstSlot + MaxLamps, ListRows };
    enum EffectRow : int { EngineLight, EngineBrightness, EffectRows };
    enum LightRow : int {
        Type, Visibility, Brightness, Size, Hue, Saturation, Range, Shadows, Lights, PathPoints,
        Streak, Brush, Twist, Pivot, Segments, EndHue, InnerBeam, OuterBeam, Rotate, LightRows
    };
    /// The game's own ends at 100 %, the way of one frame. The page goes on from there.
    static constexpr int LongestShutter = 800;
    /// The game leaves out the rows of what is switched off.
    [[nodiscard]] static bool HasRow(const GameSettings& game, int row) noexcept {
        return row == Shutter                          ? game.motion_blur
               : row >= Aperture && row <= FocusGuide ? game.depth_of_field
                                                      : row != Roll || game.camera != GameSettings::Internal;
    }
    /// All types have the same rows in the same place, and those of their own shape after them.
    [[nodiscard]] static bool HasRow(const Light& light, int row) noexcept {
        switch (row) {
        case PathPoints:
        case Streak:
        case Brush:
            return light.type == Light::Paint;
        case Twist:
        case Pivot:
        case Segments:
        case EndHue:
            return light.type == Light::Paint && light.brush_bar;
        case InnerBeam:
        case OuterBeam:
            return light.HasBeam();
        case Rotate:
            return light.IsPanel();
        default:
            return true;
        }
    }

    /// For each sample of the pad: takes what is the page's and leaves the game the rest.
    /// `photo`: photo mode is open. `camera`: the last frame's.
    void OnPad(Pad& pad, std::uint64_t time_us, bool photo, const std::optional<Camera>& camera,
               const GameSettings& game, const Past& past) {
        const Pad raw = pad;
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
            reset_at = 0;
        } else if (!open && time_us >= reopen_at) {
            open = true;
            if (!reset_at) { // photo mode is new: everything as it is the first time
                // Not in the game's first frames of photo mode, which can miss it.
                reset_at = time_us + 300'000;
                slots = {};
                scene = 100;
                shutter = 100;
                guides = false;
                engine = true;
                engine_brightness = 100;
                list_row = FirstSlot;
                effect_row = EngineLight;
                light_row = Brightness;
                moves_camera = false;
            }
            tab = Tab::Game;
            slot = -1;
            edits_path = false;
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
            // The game's RESET CAMERA, also for a new photo mode: the game keeps the camera as it was left.
            // Only that of CAMERA CLOSE is complete.
            to_close = time_us >= reset_at && time_us - reset_at < 3'000'000 && game.camera != GameSettings::Close;
            if (to_close) {
                // Follow brings the game to the row. It takes a moment to show a press.
                if (game.row == CameraKind && time_us >= pulse_next + 200'000) {
                    Pulse(Left, time_us);
                }
            } else if ((pressed & L3) || time_us >= reset_at) {
                if (Pulse(Triangle, time_us)) {
                    reset_at = Never;
                }
                roll.reset();
            }
            if (slot >= 0) {
                OnLight(pressed, raw, seconds, camera, game);
            } else if (tab == Tab::Lighting) {
                OnList(pressed, camera, game);
            } else if (tab == Tab::Effects) {
                OnEffects(pressed);
            } else if (tab == Tab::Rewind) {
                OnRewind(pressed, raw, seconds, past);
            } else {
                OnGame(pressed, time_us, game);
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
    /// The row of the game's list, the slot list, the effects or the open light.
    [[nodiscard]] int Row() const noexcept {
        return slot >= 0 ? light_row : tab == Tab::Game ? game_row : tab == Tab::Effects ? effect_row : list_row;
    }
    /// The roll in degrees the camera is to have, once when it is new.
    [[nodiscard]] std::optional<int> TakeRoll() noexcept {
        return std::exchange(roll, std::nullopt);
    }
    /// FOCUS GUIDE is on.
    [[nodiscard]] bool Guides() const noexcept {
        return guides;
    }
    /// What is in focus is to be shown over the picture.
    [[nodiscard]] bool ShowsFocus(const GameSettings& game) const noexcept {
        return guides && open && tab == Tab::Game && !bare && !photo_due && !takes_photo && game.depth_of_field;
    }
    /// SHUTTER SPEED from 100 % on, where the game's own ends.
    [[nodiscard]] int WantedShutter() const noexcept {
        return shutter;
    }
    /// Whether a photo is to be taken, once for each press of Cross.
    [[nodiscard]] bool TakePhoto() noexcept {
        return std::exchange(takes_photo, false);
    }
    /// How many steps back the race is to be.
    [[nodiscard]] int Back() const noexcept {
        return back;
    }
    [[nodiscard]] int ShownRoll(const GameSettings& game) const noexcept {
        return roll.value_or(game.roll);
    }
    /// The open light, -1 for the list.
    [[nodiscard]] int Slot() const noexcept {
        return slot;
    }
    /// The path of the open light is shown with its points, and the buttons are for them.
    [[nodiscard]] bool EditsPath() const noexcept {
        return edits_path;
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
    /// ENGINE LIGHT is on, and ENGINE BRIGHTNESS in percent.
    [[nodiscard]] bool Engine() const noexcept {
        return engine;
    }
    [[nodiscard]] int BrightnessOfEngine() const noexcept {
        return engine_brightness;
    }
    [[nodiscard]] Lighting ToLighting() const {
        Lighting out;
        for (const auto& light : slots) {
            if (light && light->visible) {
                out.lamps[out.count++] = light->ToLamp();
            }
        }
        out.scene = float(scene) / 100.0f;
        out.engine = engine ? float(engine_brightness) / 100.0f : 0.0f;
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
        const int wanted = game_row >= FirstOwn || parked || to_close ? int(CameraKind) : game_row;
        if (game.row >= 0 && now >= arrives_at) {
            at_row = game.row;
        }
        if (at_row != wanted) {
            const auto steps = [&](std::uint32_t way) {
                int row = at_row, count = 0;
                do {
                    NextOfGame(row, way, game);
                } while (++count < FirstOwn && row != wanted);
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
            Step(row, way, FirstOwn);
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

    void OnGame(std::uint32_t pressed, std::uint64_t now, const GameSettings& game) {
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
        if (side && game_row == FocusGuide) {
            guides = side > 0;
        } else if (side && game_row == Ship) {
            Pulse(side < 0 ? L1 : R1, now); // the game's SELECT SHIP
        } else if (side && game_row == Shutter && game.row == Shutter &&
                   (shutter > 100 || (side > 0 && game.shutter >= 100 && !repeats))) { // held, it stops at 100 %
            shutter = std::clamp(shutter + side * 50, 100, LongestShutter);
            hidden |= Left | Right;
        } else if (side && game_row == Roll) {
            int degrees = ShownRoll(game) + side * (repeats > 12 ? 5 : 1);
            degrees += degrees <= -180 ? 360 : degrees > 180 ? -360 : 0;
            roll = degrees;
        }
    }

    void OnList(std::uint32_t pressed, const std::optional<Camera>& camera, const GameSettings& game) {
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
                    const Vec3 ship = ShipInView(*camera, game); // beside it, towards it
                    light.emplace().position = camera->ToWorld({ship[0] + 3.0f, ship[1] + 3.0f, ship[2] - 4.0f});
                    Vec3 aim = camera->ToWorld(ship);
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

    void OnEffects(std::uint32_t pressed) {
        if (NextTab(pressed)) {
            return;
        }
        if (pressed & Circle) {
            SwitchTab(Tab::Game);
            return;
        }
        if (engine) { // else the brightness is left out
            Step(effect_row, pressed, EffectRows);
        }
        const int side = Side(pressed);
        if (effect_row == EngineLight) {
            engine = side ? side < 0 : engine;
        } else {
            engine_brightness = pressed & Square ? 100 : std::clamp(engine_brightness + side * 5, 5, 200);
        }
    }

    /// The internal camera has none in front of it.
    [[nodiscard]] static Vec3 ShipInView(const Camera& camera, const GameSettings& game) noexcept {
        const Vec3 ship = game.ship ? camera.ToView(*game.ship) : Vec3{};
        return ship[2] < 5.0f ? Vec3{0.0f, -1.0f, 10.0f} : ship;
    }
    /// A gentle line above and behind the ship as the camera sees it, across the picture.
    static void NewPath(Light& light, const Camera& camera, const GameSettings& game) {
        const Vec3 ship = ShipInView(camera, game);
        light.path = {};
        light.path.target = camera.ToWorld(ship);
        const float behind = ship[2] + 2.0f;
        const float half = std::min(1.1f * behind / camera.scale_x, 20.0f); // a little out of the picture
        for (const auto& [x, y] : {std::pair{-1.0f, 2.2f}, {-0.5f, 2.7f}, {0.0f, 2.8f}, {0.5f, 2.6f}, {1.0f, 2.4f}}) {
            light.path.points.push_back({.position = camera.ToWorld({ship[0] + x * half, ship[1] + y, behind})});
        }
    }

    /// The buttons for the points of a path.
    void OnPath(Light& light, std::uint32_t pressed, const Camera& camera, const GameSettings& game) {
        Path& path = light.path;
        if (pressed & (Left | Right)) {
            path.Choose(Side(pressed));
        } else if (pressed & (Up | Down)) {
            path.ChooseHandle(pressed & Up ? Path::Out : Path::In);
        } else if (pressed & Cross) {
            path.Add(Plus({}, camera.right, 1.5f));
        } else if (pressed & L1) {
            path.Bend();
        } else if ((pressed & Square) && !moves_camera) { // the camera pans with it
            path.chosen == Path::All ? NewPath(light, camera, game) : path.Remove();
        } else {
            return;
        }
        light.Stand();
    }

    void OnLight(std::uint32_t pressed, const Pad& raw, float seconds,
                 const std::optional<Camera>& camera, const GameSettings& game) {
        Light& light = *slots[slot];
        if (pressed & Circle) {
            if (std::exchange(edits_path, false)) {
                light.path.chosen = Path::All;
                light.path.handle.reset();
                light.Stand();
            } else {
                slot = -1;
            }
            return;
        }
        if (light.type == Light::Paint && game.ship) {
            light.path.target = *game.ship;
        }
        if (pressed & R1) {
            moves_camera = !moves_camera;
        }
        if (camera && (pressed & R3)) {
            light.MoveTo(camera->ToWorld({0.0f, 0.0f, Nearest}));
            light.PointTo(camera->forward);
        }
        if (!edits_path) {
            OnRows(light, pressed, camera, game);
        } else if (camera) {
            OnPath(light, pressed, *camera, game);
        }
        if (camera && !moves_camera) {
            const Vec3 ship = game.ship ? camera->ToView(*game.ship) : Vec3{};
            const Vec3 place = light.type == Light::Paint ? light.path.Place() : light.position;
            const Vec3 moved = Moved(place, raw, seconds, *camera, game.ship ? std::sqrt(Dot(ship, ship)) + PastShip : Farthest);
            if (moved != place) {
                light.MoveTo(moved);
            }
            if (light.LampType() != Light::Bulb) {
                const float side_way = Axis(raw.right_x), up = -Axis(raw.right_y);
                // Kept while the stick is held, so that the beam can go all the way around.
                if (side_way == 0.0f) {
                    turn_way = light.TurnOnScreen(camera->right);
                }
                light.Aim(turn_way * side_way * 1.5f * seconds, up * 1.5f * seconds);
                if (side_way != 0.0f || up != 0.0f) {
                    light.PointTo(light.direction);
                }
            }
        }
    }

    void OnRows(Light& light, std::uint32_t pressed, const std::optional<Camera>& camera, const GameSettings& game) {
        do {
            Step(light_row, pressed, LightRows);
        } while (!HasRow(light, light_row));
        const bool restore = (pressed & Square) && !moves_camera; // the camera pans with it
        const int side = Side(pressed);
        const Light standard = Light::Standard(light.type);
        const auto change = [&](int& value, int usual, int step, int low, int high) {
            value = restore ? usual : std::clamp(value + side * step, low, high);
        };
        const auto turn = [&](bool& value, bool usual = true) {
            value = restore ? usual : value != (side != 0 || (pressed & Cross));
        };
        switch (light_row) {
        case Type:
            if (restore || side) {
                const Light next = Light::Standard(restore ? Light::Stage : (light.type + side + Light::Types) % Light::Types);
                light.type = next.type;
                light.inner = next.inner;
                light.outer = next.outer;
                light.size = next.size;
                light.turned = next.turned;
                light.brush_bar = false;
                if (light.type == Light::Paint) {
                    if (light.path.points.empty()) {
                        camera ? NewPath(light, *camera, game) : light.path.points.push_back({.position = light.position});
                    }
                    light.Stand();
                }
            }
            break;
        case PathPoints:
            if (pressed & Cross) {
                edits_path = true;
                light.path.Choose(1);
                light.Stand();
            }
            break;
        case Streak:
            change(light.streak, standard.streak, 5, 0, 100);
            break;
        case Brush: {
            const bool bar = light.brush_bar;
            turn(light.brush_bar, false);
            if (light.brush_bar != bar) {
                light.size = light.brush_bar ? 20 : standard.size;
                light.turned = light.brush_bar ? 90 : standard.turned; // upright, across its way
            }
            break;
        }
        case Twist:
            change(light.twist, standard.twist, 1, 0, 20);
            break;
        case Pivot:
            turn(light.pivot_end, standard.pivot_end);
            break;
        case Segments:
            change(light.segments, standard.segments, 1, 1, 20);
            break;
        case InnerBeam:
            change(light.inner, standard.inner, 5, 5, 140);
            light.outer = std::max(light.outer, light.inner);
            break;
        case OuterBeam:
            change(light.outer, standard.outer, 5, 5, 140);
            light.inner = std::min(light.inner, light.outer);
            break;
        case Size:
            change(light.size, light.brush_bar ? 20 : standard.size, 2, 2, Light::Largest);
            break;
        case Rotate:
            change(light.turned, light.brush_bar ? 90 : standard.turned, 5, -90, 90);
            break;
        case Visibility:
            turn(light.visible);
            break;
        case Brightness:
            change(light.brightness, standard.brightness, 5, 0, 100);
            break;
        case Hue:
        case EndHue: {
            int& hue = light_row == Hue ? light.hue : light.end_hue;
            hue = restore ? 0 : (hue + side * 5 + 360) % 360;
            // A white lamp shows no hue.
            if (side && light.saturation == 0) {
                light.saturation = 100;
            }
            break;
        }
        case Saturation:
            change(light.saturation, standard.saturation, 5, 0, 100);
            break;
        case Range:
            change(light.range, standard.range, 1, 1, Light::Farthest);
            break;
        case Shadows:
            turn(light.shadows);
            break;
        case Lights:
            light.lights = restore ? standard.lights : (light.lights + side + 3) % 3;
            break;
        }
    }

    /// As seen on the screen: the stick sideways and up, the triggers away and closer. It goes as far as
    /// `limit` from the camera; one that is already further, as the camera has moved, stays there.
    [[nodiscard]] static Vec3 Moved(const Vec3& place, const Pad& raw, float seconds, const Camera& camera, float limit) {
        const float x = Axis(raw.left_x), y = -Axis(raw.left_y);
        const float in = Trigger(raw.r2) - Trigger(raw.l2);
        if (x == 0.0f && y == 0.0f && in == 0.0f) {
            return place;
        }
        Vec3 view = camera.ToView(place);
        const float start = std::sqrt(Dot(view, view));
        const float distance = std::clamp(start, 2.0f, Farthest);
        view[0] += x * distance * 0.6f * seconds;
        view[1] += y * distance * 0.6f * seconds;
        const float before = std::sqrt(Dot(view, view));
        const float after = std::clamp(before + in * distance * seconds, Nearest, std::max(limit, start));
        for (float& v : view) {
            v *= before > 1e-3f ? after / before : 1.0f;
        }
        return camera.ToWorld(view);
    }

    void Hide(Pad& pad, const Pad& raw, const GameSettings& game) noexcept {
        std::uint32_t mask = 0;
        if (open && tab == Tab::Game) {
            // With the touchpad the game stops its list until the next click, and shows nothing of it.
            mask = Up | Down | L1 | R1 | L3 | Triangle | Cross | Touchpad;
            mask |= back || leave ? Options | Circle : 0;
            mask |= bare                         ? Left | Right | Circle
                    : game_row != (game.row >= 0 ? game.row : at_row) ? Left | Right // another row's
                    : game_row == Shutter && shutter > 100            ? Left | Right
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
            // right one aims the light; a bulb leaves it for the camera.
            const bool bulb = slots[slot]->LampType() == Light::Bulb;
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

    static constexpr float Nearest = 0.5f, Farthest = 60.0f, PastShip = 12.0f;
    static constexpr std::uint64_t Never = ~std::uint64_t(0);

    bool open = false;
    bool bare = false, takes_photo = false;
    Tab tab = Tab::Game;
    int game_row = CameraKind; ///< selected on the page
    int at_row = CameraKind;   ///< and in the game, with the presses that are on their way
    int list_row = FirstSlot, effect_row = EngineLight, light_row = Brightness, slot = -1;
    bool moves_camera = false, edits_path = false;
    float turn_way = 1; ///< of the light's aim, see TurnOnScreen
    std::array<std::optional<Light>, MaxLamps> slots{};
    int scene = 100; ///< percent
    int shutter = 100;
    bool guides = false;
    bool engine = true;
    int engine_brightness = 100;
    int back = 0;            ///< steps into the past
    std::uint32_t leave = 0; ///< pressed there, the game gets it in the present
    bool photo_due = false;  ///< once the game has left FOCUS
    std::uint64_t parked_until = 0, settled_at = 0, arrives_at = 0;
    std::optional<int> roll;
    std::uint32_t last_buttons = 0, hidden = 0, pulse = 0;
    int repeats = 0;
    float played = 0; ///< parts of a step, while the race plays
    bool hide_l2 = false, hide_r2 = false;
    std::uint64_t reset_at = 0; ///< the camera, once after photo mode was opened
    bool to_close = false;      ///< CAMERA goes to CLOSE for it
    std::uint64_t last_time = 0, repeat_at = 0, reopen_at = 0, pulse_until = 0, pulse_next = 0;
};

} // namespace Vulkan::Photo
