// SPDX-License-Identifier: GPL-2.0-or-later
// wipeout: the page the port draws in place of the game's photo mode list: its state, and what it
// does with the pad. No Vulkan here, so tests/test_photo_page.cpp runs without a device.
//
// The game's own list stays alive below the page. The page moves the game's
// selection along with its own, one press for each row, and the game changes its values itself.
// Every button the page uses is hidden from the game, and stays hidden until it is let go.
#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <optional>
#include <utility>

#include "video_core/renderer_vulkan/vk_photo_camera.h"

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

class Page {
public:
    /// The game's rows, then the page's own.
    enum GameRow : int {
        CameraKind, Hud, Exposure, MotionBlur, Shutter, DepthOfField, Aperture, Focus, Ship, Roll, GameRows
    };

    /// The game leaves out the rows of what is switched off.
    [[nodiscard]] static bool HasRow(const GameSettings& game, int row) noexcept {
        return row == Shutter                      ? game.motion_blur
               : row == Aperture || row == Focus ? game.depth_of_field
                                                 : row != Roll || game.camera != GameSettings::Internal;
    }

    /// For each sample of the pad: takes what is the page's and leaves the game the rest.
    /// `photo`: photo mode is open. `camera`: the last frame's.
    void OnPad(Pad& pad, std::uint64_t time_us, bool photo, const std::optional<Camera>& camera,
               const GameSettings& game) {
        const Pad raw = pad;
        // Shown for a moment, as the camera here is a few frames old.
        if (time_us > roll_until) {
            roll.reset();
        }
        std::uint32_t pressed = Pressed(raw.buttons, time_us);
        if (!photo) {
            open = false;
            reopen_at = 0;
            game_row = at_row = 0; // where the game's list starts, too
            photo_due = false;
            reset_at = 0;
        } else if (!open && time_us >= reopen_at) {
            open = true;
            if (!reset_at) { // photo mode is new: everything as it is the first time
                // Not in the game's first frames of photo mode, which can miss it.
                reset_at = time_us + 300'000;
            }
            bare = false;
            pressed = 0;
        }
        if (open) {
            if (pressed & Cross) {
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
            OnGame(pressed, time_us, camera, game);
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
    /// Hidden with Triangle: nothing of it shows, nor of the game's menu.
    [[nodiscard]] bool Bare() const noexcept {
        return bare;
    }
    [[nodiscard]] int Row() const noexcept {
        return game_row;
    }
    /// The roll in degrees the camera is to have, while it is new.
    [[nodiscard]] std::optional<int> WantedRoll() const noexcept {
        return roll;
    }
    /// Whether a photo is to be taken, once for each press of Cross.
    [[nodiscard]] bool TakePhoto() noexcept {
        return std::exchange(takes_photo, false);
    }
    [[nodiscard]] int ShownRoll(const std::optional<Camera>& camera) const noexcept {
        return roll ? *roll : camera ? int(std::lround(camera->Roll())) : 0;
    }
    /// The pause ended.
    void Clear() noexcept {
        *this = {};
    }

private:
    static constexpr std::uint32_t Directions = Up | Down | Left | Right;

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
    /// a red line where the picture is sharp; that is for setting it, not for photos and the
    /// bare picture.
    void Follow(std::uint64_t now, const GameSettings& game) noexcept {
        if (photo_due || takes_photo) {
            parked_until = now + 300'000;
        }
        const bool parked = game_row == Focus && (bare || now < parked_until);
        const int wanted = game_row >= Ship || parked || to_close ? int(CameraKind) : game_row;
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

    void OnGame(std::uint32_t pressed, std::uint64_t now, const std::optional<Camera>& camera,
                const GameSettings& game) {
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

    void Hide(Pad& pad, const Pad& raw, const GameSettings& game) noexcept {
        std::uint32_t mask = 0;
        if (open) {
            mask = Up | Down | L3 | Triangle | Cross;
            mask |= bare                         ? Left | Right | L1 | R1 | Circle
                    : game_row != (game.row >= 0 ? game.row : at_row) ? Left | Right // another row's
                                                                      : 0;
        }
        hidden = (hidden | mask) & (raw.buttons | mask);
        pad.buttons &= ~hidden;
    }

    static void Step(int& row, std::uint32_t pressed, int rows) noexcept {
        row = (row + (pressed & Down ? 1 : 0) - (pressed & Up ? 1 : 0) + rows) % rows;
    }
    [[nodiscard]] static int Side(std::uint32_t pressed) noexcept {
        return (pressed & Right ? 1 : 0) - (pressed & Left ? 1 : 0);
    }

    static constexpr std::uint64_t Never = ~std::uint64_t(0);

    bool open = false;
    bool bare = false, takes_photo = false;
    int game_row = CameraKind; ///< selected on the page
    int at_row = CameraKind;   ///< and in the game, with the presses that are on their way
    bool photo_due = false;  ///< once the game has left FOCUS
    std::uint64_t parked_until = 0, settled_at = 0, arrives_at = 0;
    std::optional<int> roll;
    std::uint64_t roll_until = 0;
    std::uint32_t last_buttons = 0, hidden = 0, pulse = 0;
    int repeats = 0;
    std::uint64_t reset_at = 0; ///< the camera, once after photo mode was opened
    bool to_close = false;      ///< CAMERA goes to CLOSE for it
    std::uint64_t repeat_at = 0, reopen_at = 0, pulse_until = 0, pulse_next = 0;
};

} // namespace Vulkan::Photo
