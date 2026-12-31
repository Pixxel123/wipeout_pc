// SPDX-License-Identifier: GPL-2.0-or-later
// The lighting page of photo mode: what it takes from the pad, and what reaches the game.
#include <algorithm>
#include <array>
#include <cassert>
#include <cstdio>
#include <vector>

#include "video_core/renderer_vulkan/vk_photo_page.h"

using namespace Vulkan::Photo;

namespace {

Camera TestCamera() {
    Camera c;
    c.position = {10, 20, 30};
    c.right = {1, 0, 0};
    c.up = {0, 1, 0};
    c.forward = {0, 0, 1};
    c.scale_x = 1;
    c.scale_y = 1.78f;
    return c;
}

/// The game behind the page: its list, its ship and the roll of its camera.
struct Player {
    Page page;
    GameSettings game;
    int row = 0, ship = 0, resets = 0;
    int first_resets = 0; ///< those of the page itself, one after photo mode was opened
    bool opened = true;
    int misses = 0;    ///< presses of up and down the game does not see
    bool tells = true; ///< which of its rows is selected
    std::uint32_t last = 0;
    std::uint64_t now = 1'000'000;
    bool photo = true;
    Past past;
    int late_back = 0, late_row = 0;
    int changed = -1; ///< the row that left or right was for

    Pad Hold(Pad pad, int milliseconds = 16) {
        Pad out;
        for (int t = 0; t < milliseconds; t += 8) {
            now += 8'000;
            out = pad;
            game.row = tells ? late_row : -1;
            page.OnPad(out, now, photo, TestCamera(), game, past);
            past.shown = late_back;
            late_back = page.Back();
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
                    row = (row + way + Page::FirstOwn) % Page::FirstOwn;
                }
            }
            ship += (pressed & R1 ? 1 : 0) - (pressed & L1 ? 1 : 0);
            resets += (pressed & Triangle) && !opened ? 1 : 0;
            game.roll = page.TakeRoll().value_or(game.roll);
        }
        return out;
    }
    /// Photo mode has just been opened: to the page's other tab.
    void ToLighting() {
        Hold({});
        Press(R1);
        assert(page.CurrentTab() == Page::Tab::Lighting);
    }
    /// What the game gets while the button is down.
    std::uint32_t Press(std::uint32_t button) {
        const auto down = Hold({.buttons = button}).buttons;
        now += 100'000;
        Hold({});
        return down;
    }
};

bool Near(float a, float b) {
    return std::abs(a - b) < 1e-3f;
}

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
        assert(p.page.Open() && p.page.CurrentTab() == Page::Tab::Game && p.page.Row() == 0);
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
                assert(p.row == (row < Page::FirstOwn ? row : int(Page::CameraKind)));
            }
            p.Hold({.buttons = Down}, 3000); // held
            p.Hold({}, 1500);
            assert(p.page.Row() >= Page::FirstOwn || p.row == p.page.Row());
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
        assert(p.Press(Touchpad) == 0);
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
        p.ToLighting();
        p.Hold({}, 1000);
        assert(p.first_resets == 1 && p.resets == 0);
        p.Press(Down);
        p.Press(Cross);
        assert(p.page.ToLighting().count == 1);
        p.Press(Circle);
        p.Press(Circle);
        assert(p.page.ToLighting().count == 1);
        p.Press(Circle);
        p.photo = false;
        p.Hold({}, 100);
        p.photo = true;
        p.Hold({}, 1000);
        assert(p.first_resets == 2 && p.resets == 0 && p.page.ToLighting().count == 0);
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
        assert(p.game.roll == 2 && p.page.ShownRoll(p.game) == 2 && p.ship == ship);
        p.Hold({.buttons = Right}, 3000); // faster when held
        assert(p.game.roll > 60);
        p.Hold({.buttons = Right}, 3000); // and round
        p.Hold({}, 1000);
        assert(p.game.roll > -180 && p.game.roll <= 180);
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
        there_and_back(R1, L1);
        there_and_back(L1, R1);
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
        assert(p.page.Row() == Page::FocusGuide && p.row == Page::CameraKind);
    }
    { // FOCUS GUIDE: over the picture, but not in a photo, and off again in a new photo mode.
        Player p;
        p.Hold({}, 1000);
        const auto shows = [&] { return p.page.ShowsFocus(p.game); };
        for (int i = 0; i < 3; ++i) {
            p.Press(Up);
        }
        assert(p.page.Row() == Page::FocusGuide && !shows());
        assert(p.Press(Right) == 0 && shows() && p.page.Guides() && p.ship == 0);
        p.Press(Up); // on all rows
        assert(shows());
        for (const auto [there, back] : {std::pair{Triangle, Triangle}, std::pair{R1, L1}}) {
            p.Press(there);
            assert(!shows());
            p.Press(back);
            assert(shows());
        }
        p.Press(Cross);
        assert(!shows());
        p.Hold({}, 1000);
        assert(p.page.TakePhoto() && shows());
        p.game.depth_of_field = false;
        assert(!shows());
        p.game.depth_of_field = true;
        p.Press(Down);
        assert(p.Press(Left) == 0 && !shows());
        p.Press(Right);
        p.photo = false;
        p.Hold({}, 100);
        p.photo = true;
        p.Hold({}, 1000);
        assert(!p.page.Guides());
    }
    { // SHUTTER SPEED goes on where the game's own ends, and comes back to it.
        Player p;
        p.Hold({});
        for (int i = 0; i < 4; ++i) {
            p.Press(Down);
            p.Hold({}, 300);
        }
        assert(p.page.Row() == Page::Shutter && p.row == Page::Shutter);
        assert(p.Press(Right) == Right && p.page.WantedShutter() == 100); // the game's
        p.game.shutter = 100;
        assert(p.Press(Left) == Left && p.page.WantedShutter() == 100);
        assert(p.Press(Right) == 0 && p.page.WantedShutter() == 150);
        p.game.shutter = 150;
        assert(p.Press(Right) == 0 && p.page.WantedShutter() == 200);
        p.Hold({.buttons = Right}, 3000);
        assert(p.page.WantedShutter() == Page::LongestShutter);
        p.Hold({});
        // Held back, it stops at 100 %, and the game gets nothing of it.
        assert(p.Hold({.buttons = Left}, 3000).buttons == 0 && p.page.WantedShutter() == 100);
        p.game.shutter = 100;
        p.Hold({});
        assert(p.Press(Left) == Left);
        p.Press(Right);
        assert(p.page.WantedShutter() == 150);
        p.photo = false; // new again with photo mode
        p.Hold({}, 100);
        p.photo = true;
        p.Hold({}, 100);
        assert(p.page.WantedShutter() == 100);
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
        assert(p.page.Row() == 0 && p.page.CurrentTab() == Page::Tab::Game);
        assert(p.Press(Triangle) == 0 && !p.page.Bare() && p.resets == 0);
        p.Press(Triangle);
        assert(p.Press(Circle) == 0 && !p.page.Bare() && p.page.Open());
    }
    { // The slot list hides its buttons; Circle goes back to the first tab.
        Player p;
        p.ToLighting();
        for (const auto b : {Up, Down, Square, Left, Options, Cross}) {
            assert(p.Press(b) == 0);
        }
        p.Press(Circle);
        assert(p.page.Slot() < 0 && p.page.CurrentTab() == Page::Tab::Lighting);
        assert(p.Hold({.buttons = Circle}, 600).buttons == 0 && p.page.CurrentTab() == Page::Tab::Game && p.page.Open());
    }
    { // A lamp: added in front of the camera, changed, deleted.
        Player p;
        p.ToLighting();
        assert(!p.page.ToLighting().Changes());
        assert(p.Press(Cross) == 0 && p.page.Slot() == 0);
        auto lighting = p.page.ToLighting();
        assert(lighting.count == 1);
        assert(Near(lighting.lamps[0].position[2], 36.0f) && Near(lighting.lamps[0].color[0], 8.575f));
        // A stage light aims from its place to where the ship is.
        const auto& aim = lighting.lamps[0].direction;
        assert(Near(Dot(aim, aim), 1.0f) && aim[0] < 0 && aim[1] < 0 && aim[2] > 0);
        assert(Near(lighting.lamps[0].inner, std::cos(0.174533f)) && lighting.lamps[0].inner > lighting.lamps[0].outer);
        p.Press(Down);
        p.Press(Down);
        assert(p.page.Row() == Page::Brightness);
        p.Press(Right);
        assert(p.page.Slots()[0]->brightness == 40);
        p.Hold({.buttons = Right}, 1000); // repeats
        assert(p.page.Slots()[0]->brightness > 80);
        p.Hold({});
        p.Press(Square);
        assert(p.page.Slots()[0]->brightness == 35);
        p.Press(Down);
        p.Hold({.buttons = Left}, 3000); // a small lamp has sharp shadows
        p.Hold({});
        assert(p.page.Row() == Page::Size && Near(p.page.ToLighting().lamps[0].size, 0.1f));
        for (int i = 0; i < 7; ++i) {
            p.Press(Down);
        }
        assert(p.page.Row() == Page::OuterBeam);
        p.Hold({.buttons = Left}, 3000); // the outer beam takes the inner along
        p.Hold({});
        assert(p.page.Slots()[0]->outer == 5 && p.page.Slots()[0]->inner == 5);
        for (int i = 0; i < 6; ++i) {
            p.Press(Up);
        }
        p.Press(Left); // hue 355, and the white lamp gets a colour
        assert(p.page.Slots()[0]->hue == 355 && p.page.Slots()[0]->saturation == 100);
        for (int i = 0; i < 4; ++i) {
            p.Press(Up);
        }
        assert(p.page.Row() == Page::Type);
        p.Press(Right); // a bulb shines everywhere and has no beam rows
        assert(p.page.Slots()[0]->type == Light::Bulb && p.page.ToLighting().lamps[0].outer < -2.5f);
        p.Press(Down);
        p.Press(Down);
        assert(p.page.Row() == Page::Brightness);
        p.Press(Up);
        assert(p.page.Row() == Page::Visibility);
        p.Press(Cross);
        assert(!p.page.Slots()[0]->visible && p.page.ToLighting().count == 0);
        p.Press(Square);
        assert(p.page.Slots()[0]->visible);
        assert(p.Press(Circle) == 0 && p.page.Open() && p.page.Slot() == -1);
        p.Press(Square);
        assert(!p.page.Slots()[0] && !p.page.ToLighting().Changes());
    }
    { // The other types: rows of their own, and a shape that the frames of the photo fill.
        Player p;
        p.ToLighting();
        p.Press(Cross);
        using enum Page::LightRow;
        const auto rows = [&](int type) {
            while (p.page.Slots()[0]->type != type) {
                p.Press(Right);
            }
            std::vector<int> out;
            do {
                p.Press(Down);
                out.push_back(p.page.Row());
            } while (out.back() != Page::Type);
            // The same rows first.
            assert(std::equal(out.begin(), out.begin() + 8, std::array{Visibility, Brightness, Size, Hue, Saturation, Range, Shadows, Lights}.begin()));
            out.erase(out.begin(), out.begin() + 8);
            return out;
        };
        const auto lamp = [&] { return p.page.ToLighting().lamps[0]; };
        assert((rows(Light::Softbox) == std::vector<int>{Rotate, Type}));
        assert(lamp().shape == Lamp::Panel && lamp().inner == 1 && lamp().outer == 0);
        assert(Near(Dot(lamp().half_width, lamp().half_width), 1) && Near(Dot(lamp().half_height, lamp().half_height), 1));
        assert(Near(Dot(lamp().half_width, lamp().direction), 0) && Near(Dot(lamp().half_height, lamp().direction), 0));
        assert(Near(lamp().half_width[1], 0) && lamp().half_height[1] > 0); // level
        assert((rows(Light::RingLight) == std::vector<int>{InnerBeam, OuterBeam, Type}));
        assert(lamp().shape == Lamp::Ring && Near(lamp().inner, std::cos(0.0872665f)));
        assert((rows(Light::Bar) == std::vector<int>{Rotate, Type}));
        assert(Near(Dot(lamp().half_width, lamp().half_width), 2.25f));
        p.Press(Up);
        assert(p.page.Row() == Rotate);
        p.Hold({.buttons = Right}, 5000);
        p.Hold({});
        assert(p.page.Slots()[0]->turned == 90 && lamp().half_width[1] > 1); // upright
        p.Press(Square);
        assert(p.page.Slots()[0]->turned == 0);

        p.Press(Down);
        assert((rows(Light::Paint) == std::vector<int>{PathPoints, Streak, Brush, Type}));
        assert(lamp().paints && lamp().shape == Lamp::Ball && p.page.Slots()[0]->path.Count() == 5);
        p.Press(Up);
        p.Press(Right); // with a bar: twice as long as a new one, and it can be turned
        assert(lamp().shape == Lamp::Panel && Near(Dot(lamp().half_width, lamp().half_width), 1));
        p.Press(Down);
        assert(p.page.Row() == Twist);
        const Lamp upright = lamp();
        for (const auto& pose : upright.way) {
            assert(Near(pose.half_width[1], 1)); // also where it looks down at the ship
        }
        p.Press(Right);
        p.Press(Right); // half a turn on its way
        assert(lamp().way[0] == upright.way[0] && Length(Plus(lamp().way[41].half_width, upright.way[41].half_width)) < 1e-3f);
        assert(std::abs(lamp().way[20].half_width[1]) < 0.1f);
        p.Press(Square);
        assert(p.page.Slots()[0]->twist == 0);
        p.Press(Down);
        assert(p.page.Row() == Pivot && lamp().pivot == 0);
        const auto middle = StreakOf(lamp());
        p.Press(Right); // held at its end: that is on the path, and all of the bar beyond it
        const auto ends = StreakOf(lamp());
        for (std::size_t i = 0; i < ends.size(); ++i) {
            const Vec3 held = Mix(middle[i].from, middle[i].to, 0.5f);
            assert(Length(Plus(ends[i].from, held, -1.0f)) < 1e-3f && Near(Length(Plus(ends[i].to, held, -1.0f)), 2));
        }
        const Lamp first = OnPath(lamp(), 0, 42);
        assert(Length(Plus(first.position, Mix(ends[0].from, ends[0].to, 0.5f), -1.0f)) < 1e-3f);
        p.Press(Square);
        assert(!p.page.Slots()[0]->pivot_end);
        Light still = *p.page.Slots()[0]; // turned in one place: its ends move all the same
        still.path.points.resize(1);
        still.twist = 4;
        const auto turned = StreakOf(still.ToLamp());
        assert(Near(Length(Plus(turned[0].from, turned[0].to, -1.0f)), 2) && turned[0].radius > 0.03f);
        assert(Length(Plus(Mix(turned[0].from, turned[0].to, 0.5f), Mix(turned[80].from, turned[80].to, 0.5f), -1.0f)) < 1e-3f);
        p.Press(Down);
        assert(p.page.Row() == Segments && lamp().segments == 1);
        p.Press(Right);
        p.Press(Right);
        assert(lamp().segments == 3);
        p.Press(Square);
        assert(lamp().segments == 1);
        p.Press(Down);
        assert(p.page.Row() == EndHue && lamp().end_color == lamp().color && lamp().end_streak == lamp().streak);
        p.Press(Left); // the other half in another colour
        assert(p.page.Slots()[0]->end_hue == 355 && p.page.Slots()[0]->saturation == 100);
        assert(lamp().color[2] == 0 && lamp().end_color[2] > 0 && lamp().end_streak[2] > 0);
        const Vec3 half = lamp().half_width;
        assert(ColorOf(lamp(), half) == lamp().end_color && ColorOf(lamp(), Plus({}, half, -1.0f)) == lamp().color);
        assert(Near(ColorOf(lamp(), {})[2], lamp().end_color[2] / 2));
        p.Press(Square);
        assert(p.page.Slots()[0]->end_hue == 0);
        p.Press(Down);
        assert(p.page.Row() == Rotate);
        const Path kept = p.page.Slots()[0]->path;
        p.Press(Down);
        assert((rows(Light::Stage) == std::vector<int>{InnerBeam, OuterBeam, Type}) && !lamp().paints);
        rows(Light::Paint);
        assert(p.page.Slots()[0]->path.points == kept.points && lamp().shape == Lamp::Ball);

        for (const int type : {Light::Softbox, Light::RingLight, Light::Bar}) {
            const Light light = Light::Standard(type);
            const Lamp shape = light.ToLamp();
            const float w = light.Half()[0], h = light.Half()[1];
            Vec3 mean{};
            float most = 0;
            for (int frame = 0; frame < 42; ++frame) {
                const Vec3 at = OnLamp(shape, frame);
                assert(std::abs(at[0]) <= w + 1e-4f && std::abs(at[1]) <= h + 1e-4f && at[2] == 0);
                assert(type != Light::RingLight || std::abs(std::hypot(at[0], at[1]) - w) < 1e-4f);
                most = std::max(most, std::abs(at[0]));
                for (int i = 0; i < 3; ++i) {
                    mean[i] += at[i] / 42;
                }
            }
            assert(std::abs(mean[0]) < 0.08f * w && std::abs(mean[1]) < 0.08f * h && most > 0.9f * w);
        }
        assert(Near(OnLamp(Lamp{}, 5)[0], 0.3f * InsideLamp(5)[0]));
    }
    { // Light paint: the points and handles of its path.
        Player p;
        p.game.ship = TestCamera().ToWorld({0, -1, 10});
        p.ToLighting();
        p.Press(Cross);
        p.Press(Left);
        const auto light = [&]() -> const Light& { return *p.page.Slots()[0]; };
        const auto path = [&]() -> const Path& { return light().path; };
        const auto lamp = [&] { return p.page.ToLighting().lamps[0]; };
        const auto apart = [](const Vec3& a, const Vec3& b) { return Length(Plus(a, b, -1.0f)); };
        assert(light().type == Light::Paint && path().chosen == Path::All);
        // In the light's menu the stick moves the whole path.
        const Path start = path();
        p.Hold({.left_x = 255}, 300);
        p.Hold({});
        const Vec3 way = Plus(path().points[0].position, start.points[0].position, -1.0f);
        assert(way[0] > 0.5f);
        for (int i = 0; i < 5; ++i) {
            assert(apart(path().points[i].position, Plus(start.points[i].position, way)) < 1e-3f);
        }
        while (p.page.Row() != Page::PathPoints) {
            p.Press(Down);
        }
        p.Press(Cross);
        assert(p.page.EditsPath() && path().chosen == 0 && light().position == path().points[0].position);
        p.Press(Down);
        assert(!path().handle); // the first point has none of that side
        p.Press(Right);
        p.Press(Up);
        assert(path().chosen == 1 && path().handle == Path::Out);
        // Handles in one line stay so; split, the other stays where it is.
        const Vec3 point = path().points[1].position;
        p.Hold({.left_y = 0}, 300);
        p.Hold({});
        Vec3 in = path().Handle(1, Path::In), out = path().Handle(1, Path::Out);
        assert(path().points[1].position == point && Near(Dot(Unit(in), Unit(out)), -1));
        p.Press(L1);
        p.Hold({.left_x = 255}, 300);
        p.Hold({});
        assert(path().points[1].split && path().Handle(1, Path::In) == in && path().Handle(1, Path::Out) != out);
        p.Press(Square);
        assert(!path().handle && !path().HasHandle(1, Path::Out) && path().HasHandle(1, Path::In) && path().Count() == 5);
        p.Press(Up);
        assert(!path().handle);
        p.Press(L1);
        assert(path().HasAllHandles() && !path().points[1].split);
        // Points: added on the curve and at its end, removed, and all at once.
        p.Press(Cross);
        assert(path().Count() == 6 && path().chosen == 2 && light().position == path().points[2].position);
        p.Press(Square);
        assert(path().Count() == 5 && path().chosen == 1);
        p.Press(Left);
        p.Press(Left);
        assert(path().chosen == Path::All);
        p.Press(L1);
        p.Press(Cross);
        assert(path().Count() == 6 && path().chosen == 5 && Near(apart(path().points[5].position, path().points[4].position), 1.5f));
        // The photo has its lamp on the whole way in even steps, always towards the ship.
        const Lamp painted = lamp();
        const auto place = [&](int i) { return painted.way[i].position; };
        float least = 1e9f, most = 0;
        for (int i = 0; i < PathSteps; ++i) {
            assert(apart(path().Steps()[i].direction, Unit(Plus(*p.game.ship, place(i), -1.0f))) < 0.05f);
            if (i) {
                least = std::min(least, apart(place(i), place(i - 1)));
                most = std::max(most, apart(place(i), place(i - 1)));
            }
        }
        assert(least > 0.7f * most && apart(place(0), path().points.front().position) < most);
        assert(apart(place(41), path().points.back().position) < most);
        // The streak goes along it. The ships mirror one that is not seen; another lamp has none.
        const auto tubes = StreakOf(painted);
        assert(tubes.size() == MaxTubes - 1 && tubes[0].from == place(0) && tubes[MaxTubes - 2].to == place(41));
        assert(tubes[7].to == tubes[8].from && tubes[4 * StreakParts].from == place(4));
        Light other = light();
        other.streak = 0;
        assert(other.ToLamp().streak == Vec3{} && StreakOf(other.ToLamp()).size() == tubes.size() && StreakOf(Light{}.ToLamp()).empty());
        other.streak = 100;
        other.brush_bar = true;
        other.size = 20;
        const auto sheet = StreakOf(other.ToLamp());
        assert(sheet.size() == MaxTubes && sheet[0].from != sheet[1].from);
        assert(Near(sheet[5].radius, std::max(apart(sheet[5].from, sheet[6].from), apart(sheet[5].to, sheet[6].to))));
        assert(Near(apart(sheet[3].from, sheet[3].to), 2) && Near(apart(sheet[MaxTubes - 1].from, sheet[MaxTubes - 1].to), 2));
        assert(OnPath(painted, 42, 42).position == place(0) && OnPath(painted, 10, 21).position == place(20));
        assert(OnPath(Light{}.ToLamp(), 7, 42) == Light{}.ToLamp());
        // Not more points than it can have; the last one stays, and a single one is no way.
        for (int i = 0; i < 20; ++i) {
            p.Press(Cross);
        }
        assert(path().Count() == Path::MaxPoints);
        for (int i = 0; i < 40; ++i) {
            p.Press(Square);
        }
        assert(path().Count() == 1 && lamp().way[0].position == light().position && lamp().way[41].position == light().position);
        p.Press(Cross);
        assert(path().Count() == 2);
        p.Press(Right);
        p.Press(Square);
        assert(path().Count() == 5);
        // Circle: back to the light's rows, then to the list.
        p.Press(Circle);
        assert(!p.page.EditsPath() && p.page.Slot() == 0 && path().chosen == Path::All);
        p.Press(Down);
        p.Press(Left);
        assert(light().streak == 30 && lamp().streak[0] > 0);
        p.Press(Down);
        p.Press(Right);
        p.Press(Up);
        p.Press(Up);
        p.Press(Cross);
        p.Hold({.right_x = 255}, 300); // a bar is aimed where it is chosen
        p.Hold({});
        assert(path().points[0].aim && !path().points[1].aim);
        assert(apart(lamp().way[0].direction, *path().points[0].aim) < 0.1f);
    }
    { // A new lamp is beside the ship, however far that is; with none in front, near the camera.
        Player p;
        p.ToLighting();
        p.game.ship = TestCamera().ToWorld({5, -20, 200});
        p.Press(Cross);
        assert(Near(p.page.Slots()[0]->position[0], 18) && Near(p.page.Slots()[0]->position[1], 3));
        assert(Near(p.page.Slots()[0]->position[2], 226));
        p.Press(Circle);
        p.Press(Square);
        p.game.ship = TestCamera().position;
        p.Press(Cross);
        assert(Near(p.page.Slots()[0]->position[2], 36));
    }
    { // Moving it: left stick on the screen, triggers in and out, right stick to the game's camera.
        Player p;
        p.ToLighting();
        p.Press(Cross);
        const auto at = [&] { return TestCamera().ToView(p.page.Slots()[0]->position); };
        const auto length = [](const Vec3& v) { return std::sqrt(Dot(v, v)); };
        const Vec3 start = at();
        const Vec3 aim = p.page.Slots()[0]->direction;
        assert((p.Hold({.right_x = 255}, 200) == Pad{}));
        assert(p.page.Slots()[0]->direction[0] > aim[0] + 0.1f && Near(p.page.Slots()[0]->direction[1], aim[1]));
        p.Hold({.right_y = 0}, 200);
        assert(p.page.Slots()[0]->direction[1] > aim[1] + 0.1f);
        // Held, it goes around until it points at the camera; then right is still right on the screen.
        const auto beam = [&] { return p.page.Slots()[0]->direction; };
        for (int i = 0; i < 400 && beam()[2] > -0.6f; ++i) {
            p.Hold({.right_x = 255}, 16);
        }
        assert(beam()[2] <= -0.6f);
        p.Hold({}, 50);
        const float toward = beam()[0];
        p.Hold({.right_x = 255}, 100);
        assert(beam()[0] > toward + 0.05f && beam()[2] < 0);
        p.Press(Right); // a bulb
        Pad game = p.Hold({.left_x = 255, .right_x = 200, .right_y = 40}, 200);
        assert((game == Pad{.left_x = 200, .left_y = 40}));
        assert(at()[0] > start[0] + 0.5f && Near(at()[1], start[1]) && Near(at()[2], start[2]));
        p.Hold({.left_y = 0}, 200);
        assert(at()[1] > start[1] + 0.5f);
        const Vec3 before = at();
        game = p.Hold({.buttons = R2, .r2 = 255}, 200);
        assert(game == Pad{});
        assert(length(at()) > length(before) + 1.0f);
        assert(Near(at()[0] / at()[2], before[0] / before[2])); // stays in place on the screen
        // Not much further than the ship, when that is known; pushed on, it stays there.
        p.game.ship = TestCamera().ToWorld({0, 0, 8});
        p.Hold({.buttons = R2, .r2 = 255}, 5'000);
        assert(Near(length(at()), 20.0f));
        p.Hold({.left_x = 255}, 500);
        assert(Near(length(at()), 20.0f));
        // The camera came closer to its ship: the light does not jump, and still comes nearer.
        p.game.ship = TestCamera().ToWorld({0, 0, 3});
        p.Hold({.buttons = R2, .left_x = 0, .r2 = 255}, 100);
        assert(length(at()) > 19.5f && length(at()) < 20.1f);
        p.Hold({.buttons = L2, .l2 = 255}, 100);
        assert(length(at()) < 19.5f);
        p.game.ship.reset();
        p.Hold({.buttons = R2, .r2 = 255}, 5'000);
        assert(Near(length(at()), 60.0f));
        p.Hold({.buttons = L2, .l2 = 255}, 10'000);
        assert(length(at()) > 0.45f && length(at()) < 0.6f);
        // Back to the list with the trigger still held: the game does not tilt.
        p.Hold({.buttons = L2 | Circle, .l2 = 255});
        assert(p.page.Slot() == -1 && (p.Hold({.buttons = L2, .l2 = 255}) == Pad{}));
        p.Hold({});
        assert((p.Hold({.buttons = L2, .l2 = 255}) == Pad{.buttons = L2, .l2 = 255}));
    }
    { // R1 gives the sticks to the camera, R3 brings the lamp there.
        Player p;
        p.ToLighting();
        p.Press(Cross);
        const Vec3 start = p.page.Slots()[0]->position;
        assert(p.Press(R1) == 0 && p.page.MovesCamera());
        const Pad sticks{.left_x = 255, .right_y = 0, .r2 = 90};
        assert(p.Hold(sticks, 200) == sticks && p.page.Slots()[0]->position == start);
        assert(p.Press(R3) == 0 && Near(p.page.Slots()[0]->position[2], 30.5f));
        assert(p.page.Slots()[0]->direction == TestCamera().forward);
    }
    { // The game's own light.
        Player p;
        p.ToLighting();
        p.Press(Up);
        assert(p.page.Row() == Page::SceneLight);
        p.Press(Left);
        assert(p.page.Scene() == 95 && p.page.ToLighting().Changes());
        p.page.Clear();
        assert(!p.page.Open() && !p.page.ToLighting().Changes());
    }
    { // The engines, on the tab after LIGHTING. They are no reason for the lamps' pass.
        Player p;
        p.ToLighting();
        p.Press(R1);
        assert(p.page.CurrentTab() == Page::Tab::Effects && p.page.Row() == Page::EngineLight);
        assert(p.page.Engine() && p.page.ToLighting().EngineLevel(false) == 1.0f);
        p.Press(Down);
        p.Press(Right);
        assert(p.page.Row() == Page::EngineBrightness && p.page.BrightnessOfEngine() == 105);
        assert(p.page.ToLighting().EngineLevel(false) == 1.05f && !p.page.ToLighting().Changes());
        p.Hold({.buttons = Left}, 5000);
        assert(p.page.BrightnessOfEngine() == 5);
        p.Hold({});
        p.Press(Square);
        assert(p.page.BrightnessOfEngine() == 100);
        p.Press(Up);
        p.Press(Right);
        assert(!p.page.Engine() && p.page.ToLighting().EngineLevel(false) == 0.0f);
        assert(p.page.ToLighting().EngineLevel(true) == 0.0f);
        p.Press(Down); // no brightness then
        assert(p.page.Row() == Page::EngineLight);
        p.Press(Left);
        assert(p.page.Engine());
        (void)p.page.TakePhoto();
        assert(p.Press(Cross) == 0 && p.page.TakePhoto());
        const Pad sticks{.left_x = 200, .right_y = 90, .l2 = 80};
        assert(p.Hold(sticks) == sticks); // for the camera
        p.Hold({});
        assert(p.Press(Circle) == 0 && p.page.CurrentTab() == Page::Tab::Game && p.page.Open());
    }
    { // They keep their brightness when the scene gets dark.
        Lighting dark;
        dark.scene = 0.25f;
        assert(dark.EngineLevel(false) * dark.SceneLevel() == 1.0f);
        dark.scene = 0.0f;
        assert(dark.EngineLevel(true) == 1.0f && dark.SceneLevel() > 0.0f && dark.EngineLevel(false) * dark.SceneLevel() == 1.0f);
    }
    Light light;
    light.saturation = 100;
    assert((light.Tint() == Vec3{1, 0, 0}));
    assert(Near(light.ToLamp().color[0], 8.575f) && light.ToLamp().color[1] == 0.0f);
    light.saturation = 50; // half on the screen is a fifth of the light
    assert(std::abs(light.ToLamp().color[1] / light.ToLamp().color[0] - 0.214f) < 0.001f);
    light.saturation = 0;
    assert(light.ToLamp().color[0] == light.ToLamp().color[2]);
    light.saturation = 100;
    light.hue = 120;
    assert((light.Tint() == Vec3{0, 1, 0}));
    light.hue = 240;
    assert((light.Tint() == Vec3{0, 0, 1}));
    {
        // Into the past, and the present is back before the game hears of leaving.
        Player p;
        p.past.steps = 60;
        p.Hold({});
        p.Press(L1);
        assert(p.page.CurrentTab() == Page::Tab::Rewind && p.page.Back() == 0);
        p.Press(Right);
        assert(p.page.Back() == 0);
        assert(p.Press(Left) == 0 && p.Press(Left) == 0 && p.page.Back() == 6);
        p.Press(Right);
        assert(p.page.Back() == 3);
        assert(p.Press(Down) == 0 && p.page.Back() == 33);
        assert(p.Press(Up) == 0 && p.page.Back() == 3);
        (void)p.page.TakePhoto();
        assert(p.Press(Cross) == 0 && p.page.TakePhoto());
        p.Press(Square);
        assert(p.page.Back() == 0);
        p.Hold({.buttons = Left}, 1352); // held, it plays for a second
        assert(std::abs(p.page.Back() - 33) <= 1);
        p.Hold({});
        const int before = p.page.Back();
        p.Hold({.buttons = Right}, 852);
        assert(std::abs(before - p.page.Back() - 18) <= 1);
        p.Hold({.buttons = Left}, 5000);
        assert(p.page.Back() == 60);
        const Pad sticks{.left_x = 200, .right_y = 90, .l2 = 80};
        assert(p.Hold(sticks) == sticks); // for the camera
        for (const auto button : {Circle, Options}) {
            p.Hold({});
            p.Press(Left);
            assert(p.page.Back() > 0 && p.past.shown > 0);
            const int back = p.page.Back();
            assert(p.Press(Options) == 0 && p.Press(L1) == 0 && p.page.CurrentTab() == Page::Tab::Effects);
            assert(p.Press(R1) == 0 && p.Press(Circle) == 0);
            assert(p.page.CurrentTab() == Page::Tab::Game && p.page.Back() == back); // it stays
            bool got = false;
            for (int t = 0; t < 40; ++t) {
                const auto buttons = p.Hold({.buttons = t < 10 ? button : 0u}, 8).buttons;
                assert(!(buttons & (Circle | Options)) || p.past.shown == 0);
                got |= (buttons & button) != 0;
            }
            assert(got && p.page.Back() == 0);
            p.now += 2'000'000;
            p.Hold({});
            p.Press(L1);
            assert(p.page.CurrentTab() == Page::Tab::Rewind);
        }
    }
    std::puts("photo page: ok");
}
