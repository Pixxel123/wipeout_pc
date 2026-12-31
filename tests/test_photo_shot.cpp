// SPDX-License-Identifier: GPL-2.0-or-later
// Four pictures become one of twice the size.
#undef NDEBUG
#include <cassert>
#include <cmath>
#include <cstdio>

#include "video_core/renderer_vulkan/vk_photo_shot.h"

using namespace Vulkan::Photo;

static void TestMode() {
    Mode mode;
    mode.OnFrame(false, false); // race
    assert(!mode.Active());
    mode.OnFrame(true, false); // pause menu
    assert(!mode.Active() && !mode.Shown());
    mode.OnFrame(true, true); // photo mode
    assert(mode.Active() && mode.Shown());
    mode.OnFrame(true, false); // back in the pause menu
    assert(mode.Active() && !mode.Shown());
    mode.OnFrame(true, true); // photo mode again
    assert(mode.Shown());
    mode.OnFrame(false, false); // back in the race
    assert(!mode.Active() && !mode.Shown());
    mode.OnFrame(true, false); // paused again
    assert(!mode.Active());
    mode.OnFrame(false, true); // the camera alone is not photo mode
    assert(!mode.Active());
}

int main() {
    TestMode();
    // What a camera sees at a place, as a slope: each part samples it where its pixels end up.
    constexpr std::size_t W = 6, H = 5;
    const auto scene = [](float x, float y) { return std::uint8_t(std::lround(8 * x + 16 * y)); };
    Shot shot;
    assert(!shot.Active() && shot.Shift()[0] == 0.0f);
    assert(shot.OnFrame(true, true) == Shot::Step::None);
    shot.Start();
    std::vector<std::uint8_t> whole;
    int count = 0, restarts = 0, captures = 0;
    bool taken = true;
    float progress = 0.0f;
    for (int frame = 0; shot.Active() && frame < 2000; ++frame) {
        const int part = shot.Part();
        assert(shot.Progress(42) >= progress && shot.Progress(42) <= 1.0f);
        progress = shot.Progress(42);
        const auto step = shot.OnFrame(count >= 42, taken);
        count = std::min(count + 1, 42);
        if (step == Shot::Step::Restart) {
            ++restarts;
            count = 0;
        } else if (step == Shot::Step::Capture) {
            assert(count == 42);
            ++captures;
            taken = false;
            std::vector<std::uint8_t> pixels(W * H * 4);
            const auto [sx, sy] = shot.Shift();
            for (std::size_t y = 0; y < H; ++y) {
                for (std::size_t x = 0; x < W; ++x) {
                    // The scene moved by the shift, so the pixel's middle shows a place before it.
                    pixels[(y * W + x) * 4] = scene(float(x) + 0.5f - sx, float(y) + 0.5f - sy);
                }
            }
            Weave(whole, pixels, W, H, part);
        } else if (!taken) {
            taken = true;
        }
    }
    assert(!shot.Active() && restarts == 4 && captures == 4);
    for (std::size_t y = 0; y < H * 2; ++y) {
        for (std::size_t x = 0; x < W * 2; ++x) {
            assert(whole[(y * W * 2 + x) * 4] ==
                   scene((float(x) + 0.5f) / 2.0f, (float(y) + 0.5f) / 2.0f));
        }
    }
    // A scene 1920 wide in a picture of 1280.
    assert(ToScene({0.25f, -0.25f}, 1920)[0] == 0.25f);
    picture_width = 1280;
    assert(ToScene({0.25f, -0.25f}, 1920)[0] == 0.375f && ToScene({0.25f, -0.25f}, 1920)[1] == -0.375f);
    // A picture that never gets ready is given up.
    shot.Start();
    auto step = Shot::Step::None;
    for (int frame = 0; frame < 2000 && step != Shot::Step::Failed; ++frame) {
        step = shot.OnFrame(false, true);
    }
    assert(step == Shot::Step::Failed && !shot.Active());
    // The ship is kept from the picture's first frames on, until the last ones the game took have come.
    using Step = Keeping::Step;
    Keeping keeping;
    assert(keeping.OnScene(false, 0, 60) == Step::None);
    for (int count = 0; count < 60; ++count) {
        assert(keeping.OnScene(true, count, 60) == (count <= 4 ? Step::Start : Step::Keep));
    }
    for (int i = 0; i < 6; ++i) {
        assert(keeping.OnScene(false, 60, 60) == (i < 3 ? Step::Keep : Step::None));
    }
    // The camera turns while the game blends; it starts again later than it is seen to.
    assert(keeping.OnScene(true, 0, 60) == Step::Start && keeping.OnScene(true, 30, 60) == Step::Keep);
    assert(keeping.OnScene(false, 30, 60) == Step::None && keeping.OnScene(true, 7, 60) == Step::Start);
    std::puts("photo shot: ok");
}
