// SPDX-License-Identifier: GPL-2.0-or-later
// The page in photo mode: what it takes from the pad, and what reaches the game.
#include <algorithm>
#include <array>
#include <cassert>
#include <cstdio>

#include "video_core/renderer_vulkan/vk_photo_page.h"

using namespace Vulkan::Photo;

namespace {

Camera TestCamera() {
    Camera c;
    c.right = {1, 0, 0};
    c.up = {0, 1, 0};
    c.forward = {0, 0, 1};
    return c;
}

/// The game behind the page: its list, and a camera that turns with its triggers.
struct Player {
    Page page;
    GameSettings game;
    int row = 0, ship = 0, resets = 0;
    int first_resets = 0; ///< those of the page itself, one after photo mode was opened
    bool opened = true;
    int misses = 0;    ///< presses of up and down the game does not see
    bool tells = true; ///< which of its rows is selected
    float roll = 0;
    std::uint32_t last = 0;
    std::array<float, 8> late{}; ///< the camera the page sees is some samples old
    std::uint64_t now = 1'000'000;
    bool photo = true;
    int late_row = 0;
    int changed = -1; ///< the row that left or right was for

    Pad Hold(Pad pad, int milliseconds = 16) {
        Pad out;
        for (int t = 0; t < milliseconds; t += 8) {
            now += 8'000;
            out = pad;
            game.row = tells ? late_row : -1;
            page.OnPad(out, now, photo, Seen(), game);
            const std::uint32_t pressed = out.buttons & ~last;
            const bool lets_go = last & ~out.buttons & Triangle;
            last = out.buttons;
            opened = !photo || (opened && !lets_go);
            if (opened && photo) {
                first_resets += pressed & Triangle ? 1 : 0;
                out.buttons &= ~Triangle;
            }
            if ((pressed & (Up | Down)) && misses > 0) {
                --misses;
                continue;
            }
            if (tells && (pressed & (Left | Right))) {
                changed = row;
            }
            if (row == Page::CameraKind && (pressed & Left)) {
                game.camera = (game.camera + GameSettings::Kinds - 1) % GameSettings::Kinds;
            }
            late_row = row;
            for (const int way : {pressed & Down ? 1 : 0, pressed & Up ? -1 : 0}) {
                for (bool on = way != 0; on; on = !Page::HasRow(game, row)) {
                    row = (row + way + Page::Ship) % Page::Ship;
                }
            }
            ship += (pressed & R1 ? 1 : 0) - (pressed & L1 ? 1 : 0);
            resets += (pressed & Triangle) && !opened ? 1 : 0;
            if (page.WantedRoll()) {
                roll = float(*page.WantedRoll());
            }
            std::move(late.begin() + 1, late.end(), late.begin());
            late.back() = roll;
        }
        return out;
    }
    [[nodiscard]] Camera Seen() const {
        Camera c = TestCamera();
        const float s = std::sin(late[0] / 57.29578f), k = std::cos(late[0] / 57.29578f);
        c.right = {k, s, 0};
        c.up = {-s, k, 0};
        return c;
    }
    /// What the game gets while the button is down.
    std::uint32_t Press(std::uint32_t button) {
        const auto down = Hold({.buttons = button}).buttons;
        now += 100'000;
        Hold({});
        return down;
    }
};

} // namespace

int main() {
    const std::uint32_t every[] = {L3, R3, Options, Up, Right, Down, Left, L1, R1, Triangle, Circle, Cross, Square};
    { // Outside photo mode nothing is touched.
        Player p;
        p.photo = false;
        for (const auto b : every) {
            assert(p.Press(b) == b);
        }
        assert(!p.page.Open());
    }
    { // The page opens with photo mode, and Circle leaves both.
        Player p;
        p.Hold({});
        assert(p.page.Open() && p.page.Row() == 0);
        assert(p.Press(Circle) == Circle && !p.page.Open());
        p.photo = false;
        p.Hold({}, 100);
        p.photo = true;
        p.Hold({});
        assert(p.page.Open());
        // Photo mode stayed open after all: so does the page.
        p.Press(Circle);
        p.Hold({}, 1100);
        assert(p.page.Open());
    }
    { // The game's selection goes along, past the rows it leaves out, and waits below the page's own.
        for (const int kind : {0, 1, 2, 3}) {
            const bool on = kind & 1;
            Player p;
            p.tells = kind & 2;
            p.game.motion_blur = p.game.depth_of_field = on;
            p.Hold({});
            for (int i = 0; i < 40; ++i) {
                p.Press(i < 23 ? Down : Up);
                p.Hold({}, 300);
                const int row = p.page.Row();
                assert(Page::HasRow(p.game, row));
                assert(p.row == (row < Page::Ship ? row : int(Page::CameraKind)));
            }
            p.Hold({.buttons = Down}, 3000); // held
            p.Hold({}, 1500);
            assert(p.page.Row() >= Page::Ship || p.row == p.page.Row());
        }
    }
    { // The game misses presses: its selection still gets there, and nothing else is changed before.
        Player p;
        p.Hold({});
        p.misses = 3;
        for (int i = 0; i < 3; ++i) {
            p.Press(Down);
        }
        assert(p.page.Row() == Page::MotionBlur && p.row != Page::MotionBlur);
        assert(p.Press(Right) == 0 && p.changed == -1);
        p.Hold({}, 2000);
        assert(p.row == Page::MotionBlur);
        assert(p.Press(Right) == Right && p.changed == Page::MotionBlur);
        // As when it is on FOCUS for another reason.
        p.row = Page::Focus;
        p.Hold({}, 1500);
        assert(p.row == Page::MotionBlur);
        // What is held while a photo is taken does nothing afterwards.
        p.page.Ignore(Circle);
        assert(p.Hold({.buttons = Circle}, 100).buttons == 0 && p.page.Open());
        p.Hold({});
        assert(p.Press(Circle) == Circle);
    }
    { // On the game's rows it changes the values itself; sticks, triggers and pan stay its own.
        Player p;
        p.Hold({}, 1000);
        assert(p.Press(Right) == Right && p.Press(Left) == Left && p.Press(Cross) == 0 && p.Press(Square) == Square);
        assert(p.Press(Options) == Options);
        const Pad sticks{.left_x = 200, .left_y = 10, .right_x = 3, .right_y = 90, .l2 = 80, .r2 = 0};
        assert(p.Hold(sticks) == sticks);
        assert(p.ship == 0 && p.resets == 0);
        p.Press(L3);
        assert(p.resets == 1);
    }
    { // The camera is where it belongs each time photo mode is opened, and is left alone then.
        Player p;
        p.Hold({}, 200);
        assert(p.first_resets == 0);
        p.Hold({}, 5000);
        assert(p.first_resets == 1 && p.resets == 0);
        p.Press(Circle);
        p.photo = false;
        p.Hold({}, 100);
        p.photo = true;
        p.Hold({}, 1000);
        assert(p.first_resets == 2 && p.resets == 0);
    }
    { // From another camera it goes to CLOSE first, also with another row selected in the game.
        for (const int first_row : {0, 3}) {
            Player p;
            p.game.camera = GameSettings::Kinds - 1;
            p.row = p.late_row = first_row;
            p.Hold({}, 5000);
            assert(p.game.camera == GameSettings::Close && p.first_resets == 1);
            assert(p.changed == Page::CameraKind && p.row == p.page.Row());
        }
    }
    { // SHIP and ROLL.
        Player p;
        p.Hold({});
        p.Press(Up);
        p.Press(Up);
        assert(p.page.Row() == Page::Ship);
        p.Press(Right);
        p.Hold({}, 100);
        (void)p.page.TakePhoto();
        assert(p.ship == 1 && p.Press(Cross) == 0);
        assert(p.page.TakePhoto() && !p.page.TakePhoto()); // one photo for each press
        p.Press(Left);
        p.Hold({}, 100);
        p.Press(Left);
        assert(p.ship == -1);
        p.Press(Down);
        assert(p.page.Row() == Page::Roll);
        const int ship = p.ship;
        for (const int side : {1, 1, 1, -1}) {
            p.Press(side > 0 ? Right : Left);
        }
        p.Hold({}, 1000);
        assert(p.roll == 2 && !p.page.WantedRoll() && p.page.ShownRoll(p.Seen()) == 2 && p.ship == ship);
        p.Hold({.buttons = Right}, 3000); // faster when held
        assert(p.roll > 60);
        p.Hold({.buttons = Right}, 3000); // and round
        p.Hold({}, 1000);
        assert(p.page.ShownRoll(p.Seen()) == int(p.roll) && p.roll > -180 && p.roll <= 180);
        p.game.camera = GameSettings::Internal; // which cannot roll
        p.Press(Up);
        p.Press(Down);
        assert(p.page.Row() == 0 && p.row == 0);
    }
    { // The game's red line of FOCUS shows only while that is set.
        Player p;
        p.Hold({});
        while (p.page.Row() != Page::Focus) {
            p.Press(Up);
        }
        p.Hold({}, 300);
        assert(p.row == Page::Focus);
        const auto there_and_back = [&](std::uint32_t there, std::uint32_t back) {
            p.Press(there);
            p.Hold({}, 300);
            assert(p.row == Page::CameraKind);
            p.Press(back);
            p.Hold({}, 300);
            assert(p.row == Page::Focus && p.page.Row() == Page::Focus);
        };
        there_and_back(Triangle, Triangle);
        p.Press(Cross);
        bool taken = false;
        for (int t = 0; t < 60 && !taken; ++t) {
            p.Hold({}, 8);
            taken = p.page.TakePhoto();
        }
        assert(taken && p.row == Page::CameraKind);
        p.Hold({}, 800);
        assert(p.row == Page::Focus && !p.page.TakePhoto());
        p.Press(Down);
        assert(p.page.Row() == Page::Ship && p.row == Page::CameraKind);
    }
    { // The game's settings, as measured.
        const auto from = [](float aperture, float focus, int camera) {
            return GameSettings::From({aperture, focus, 65, 0.71f, 1.36f}, {camera, 0, 1, 1});
        };
        const GameSettings close = from(3.02f, 29.2f, 0);
        assert(close.aperture == 64 && close.focus == 29 && close.shutter == 71 && close.exposure == 74);
        assert(from(4.7f, 10, 0).aperture == 40 && from(4.7f, 10, 0).focus == 5 && from(4.7f, 10.8f, 0).focus == 6);
        assert(from(7.5f, 152, 0).focus == 73 && from(0.5f, 986, 0).focus == 100 && from(0.5f, 6, 0).focus == 0);
        assert(from(1.24f, 10, 1).aperture == 40 && from(2, 10, 1).aperture == 0 && from(2.25f, 10, 2).aperture == 0);
    }
    { // Hidden: Triangle brings it back, and nothing changes meanwhile.
        Player p;
        p.Hold({});
        assert(p.Press(Triangle) == 0 && p.page.Bare() && p.page.Open());
        for (const auto b : {Down, Right, R1, Cross}) {
            assert(p.Press(b) == 0);
        }
        assert(p.page.Row() == 0);
        assert(p.Press(Triangle) == 0 && !p.page.Bare() && p.resets == 0);
        p.Press(Triangle);
        assert(p.Press(Circle) == 0 && !p.page.Bare() && p.page.Open());
    }
    std::puts("photo page: ok");
}
