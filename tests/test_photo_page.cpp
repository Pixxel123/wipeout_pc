// SPDX-License-Identifier: GPL-2.0-or-later
// The lighting page of photo mode: what it takes from the pad, and what reaches the game.
#include <cassert>
#include <cstdio>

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

struct Player {
    Page page;
    std::uint64_t now = 1'000'000;
    bool photo = true;

    Pad Hold(Pad pad, int milliseconds = 16) {
        Pad out;
        for (int t = 0; t < milliseconds; t += 8) {
            now += 8'000;
            out = pad;
            page.OnPad(out, now, photo, TestCamera());
        }
        return out;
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
    { // Closed: only Options is taken, and it opens the page.
        Player p;
        for (const auto b : every) {
            if (b != Options) {
                assert(p.Press(b) == b);
            }
        }
        assert(!p.page.Open() && p.Press(Options) == 0 && p.page.Open());
        assert(p.Press(Options) == 0 && !p.page.Open());
    }
    { // The slot list hides its buttons; sticks and triggers stay the game's.
        Player p;
        p.Press(Options);
        for (const auto b : {Up, Down, Triangle, Square, Cross, Left}) {
            if (p.page.Slot() >= 0) {
                p.Press(Circle);
            }
            assert(p.Press(b) == 0);
        }
        const Pad sticks{.left_x = 200, .left_y = 10, .right_x = 3, .right_y = 90, .l2 = 80, .r2 = 0};
        Player q;
        q.Press(Options);
        assert(q.Hold(sticks) == sticks);
    }
    { // Circle closes the page and does not reach the game, however long it is held.
        Player p;
        p.Press(Options);
        assert(p.Hold({.buttons = Circle}, 600).buttons == 0 && !p.page.Open());
        p.Hold({});
        assert(p.Press(Circle) == Circle);
    }
    { // The game's own tab: its list works, Circle leaves photo mode and the page with it.
        Player p;
        p.Press(Options);
        p.Press(L1);
        assert(p.page.CurrentTab() == Page::Tab::Camera);
        assert(p.Press(L1) == 0 && p.page.CurrentTab() == Page::Tab::Game);
        assert(p.Press(Down) == Down && p.Press(Cross) == Cross && p.Press(R1) == 0);
        p.Press(R1);
        assert(p.page.CurrentTab() == Page::Tab::Lighting);
        p.Press(R1);
        assert(p.Press(Circle) == Circle && !p.page.Open());
    }
    { // The ship row passes one short press on.
        Player p;
        p.Press(Options);
        p.Press(L1);
        assert(p.Hold({.buttons = Right}).buttons == R1);
        assert(p.Hold({.buttons = Right}, 80).buttons == 0);
        p.Hold({}, 100);
        assert(p.Hold({.buttons = Left}).buttons == L1);
        p.Hold({}, 100);
        p.Hold({}, 100);
        // Roll: from the camera's own, one degree a press.
        p.Press(Down);
        assert(p.page.Row() == Page::Roll && p.page.ShownRoll(TestCamera()) == 0);
        assert(p.Press(Left) == 0 && p.page.WantedRoll() == -1);
        p.Press(Left);
        assert(p.page.WantedRoll() == -2 && p.page.ShownRoll(TestCamera()) == -2);
        p.Press(Square);
        assert(p.page.WantedRoll() == 0);
        p.Hold({}, 1000);
        assert(!p.page.WantedRoll());
        assert(p.Press(Circle) == 0 && !p.page.Open());
    }
    { // A lamp: added in front of the camera, changed, deleted.
        Player p;
        p.Press(Options);
        assert(!p.page.ToLighting().Changes());
        assert(p.Press(Cross) == 0 && p.page.Slot() == 0);
        auto lighting = p.page.ToLighting();
        assert(lighting.count == 1 && lighting.lamps[0].place == Lamp::World);
        assert(Near(lighting.lamps[0].position[2], 36.0f) && Near(lighting.lamps[0].color[0], 500.0f));
        // A stage light aims from its place to where the ship is.
        const auto& aim = lighting.lamps[0].direction;
        assert(Near(Dot(aim, aim), 1.0f) && aim[0] < 0 && aim[1] < 0 && aim[2] > 0);
        assert(Near(lighting.lamps[0].inner, std::cos(0.174533f)) && lighting.lamps[0].inner > lighting.lamps[0].outer);
        p.Press(Down);
        p.Press(Down);
        assert(p.page.Row() == Page::Brightness);
        p.Press(Right);
        assert(p.page.Slots()[0]->brightness == 55);
        p.Hold({.buttons = Right}, 1000); // repeats
        assert(p.page.Slots()[0]->brightness > 80);
        p.Hold({});
        p.Press(Square);
        assert(p.page.Slots()[0]->brightness == 50);
        p.Press(Down);
        assert(p.page.Row() == Page::InnerBeam);
        p.Press(Down);
        p.Hold({.buttons = Left}, 3000); // the outer beam takes the inner along
        p.Hold({});
        assert(p.page.Slots()[0]->outer == 5 && p.page.Slots()[0]->inner == 5);
        p.Press(Down);
        p.Press(Left); // hue 355, and the white lamp gets a colour
        assert(p.page.Slots()[0]->hue == 355 && p.page.Slots()[0]->saturation == 100);
        for (int i = 0; i < 5; ++i) {
            p.Press(Up);
        }
        assert(p.page.Row() == Page::Type);
        p.Press(Right); // a bulb shines everywhere and has no beam rows
        assert(p.page.Slots()[0]->type == Light::Bulb && p.page.ToLighting().lamps[0].outer < -2.5f);
        p.Press(Down);
        p.Press(Down);
        p.Press(Down);
        assert(p.page.Row() == Page::Hue);
        p.Press(Up);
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
    { // Moving it: left stick on the screen, triggers in and out, right stick to the game's camera.
        Player p;
        p.Press(Options);
        p.Press(Cross);
        const auto at = [&] { return TestCamera().ToView(p.page.Slots()[0]->position); };
        const auto length = [](const Vec3& v) { return std::sqrt(Dot(v, v)); };
        const Vec3 start = at();
        const Vec3 aim = p.page.Slots()[0]->direction;
        assert((p.Hold({.right_x = 255}, 200) == Pad{}));
        assert(p.page.Slots()[0]->direction[0] > aim[0] + 0.1f && Near(p.page.Slots()[0]->direction[1], aim[1]));
        p.Hold({.right_y = 0}, 200);
        assert(p.page.Slots()[0]->direction[1] > aim[1] + 0.1f);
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
        p.Press(Options);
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
        p.Press(Options);
        p.Press(Up);
        assert(p.page.Row() == Page::SceneLight);
        p.Press(Left);
        assert(p.page.Scene() == 95 && p.page.ToLighting().Changes());
        p.page.Clear();
        assert(!p.page.Open() && !p.page.ToLighting().Changes());
    }
    Light light;
    light.saturation = 100;
    assert((light.Tint() == Vec3{1, 0, 0}));
    light.hue = 120;
    assert((light.Tint() == Vec3{0, 1, 0}));
    light.hue = 240;
    assert((light.Tint() == Vec3{0, 0, 1}));
    std::puts("photo page: ok");
}
