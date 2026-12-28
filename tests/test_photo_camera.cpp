// SPDX-License-Identifier: GPL-2.0-or-later
// WipEout's photo mode state and scene camera (vk_photo_camera.h). No game or device needed.
#include <cassert>
#include <cmath>
#include <cstdio>
#include <limits>

#include "video_core/renderer_vulkan/vk_photo_camera.h"

using namespace Vulkan::Photo;

static bool Near(float a, float b, float eps) { return std::abs(a - b) < eps; }

static void TestMode() {
    Mode mode;
    mode.OnFrame(false); // race
    assert(!mode.Active());
    mode.OnFrame(true); // pause menu
    assert(!mode.Active());
    mode.OnPixelShader(0x4f6cc41b);
    mode.OnFrame(true);
    assert(!mode.Active());
    mode.OnPixelShader(Mode::FlareShader); // photo mode
    mode.OnFrame(true);
    assert(mode.Active());
    mode.OnFrame(true); // a frame without the flare
    assert(mode.Active());
    mode.OnFrame(false); // back in the race
    assert(!mode.Active());
    mode.OnFrame(true); // paused again
    assert(!mode.Active());
    mode.OnPixelShader(Mode::FlareShader); // the flare alone is not photo mode
    mode.OnFrame(false);
    assert(!mode.Active());
}

static void TestCamera() {
    // From a frame capture in photo mode (six digits).
    const float m[16] = {0.00822456f, -0.434249f,   -0.956629f,   -0.95661f,
                         -0.00038293f, 1.42656f,    -0.291232f,   -0.291226f,
                         -0.83876f,   -0.00490937f, -0.00924738f, -0.00924719f,
                         -99.3709f,   24.1288f,     189.907f,     190.903f};
    const auto camera = ReadCamera(m);
    assert(camera);
    assert(Near(camera->scale_y / camera->scale_x, 16.0f / 9.0f, 0.01f));
    assert(Near(Dot(camera->right, camera->up), 0.0f, 1e-3f));
    // The camera's own position has no x, y or distance.
    const auto& p = camera->position;
    for (int c : {0, 1, 3}) {
        assert(Near(p[0] * m[c] + p[1] * m[4 + c] + p[2] * m[8 + c] + m[12 + c], 0.0f, 0.02f));
    }
    // A point given in camera space projects where the shader's inverse expects it.
    const Vec3 view{2.0f, -1.0f, 12.0f};
    const Vec3 world = camera->ToWorld(view);
    const Vec3 back = camera->ToView(world);
    for (int i = 0; i < 3; ++i) {
        assert(Near(back[i], view[i], 0.01f));
    }
    const auto clip = [&](int c) {
        return world[0] * m[c] + world[1] * m[4 + c] + world[2] * m[8 + c] + m[12 + c];
    };
    assert(Near(clip(3), 12.0f, 0.02f));
    assert(Near(clip(0) / clip(3), 2.0f * camera->scale_x / 12.0f, 2e-3f));
    assert(Near(clip(1) / clip(3), -1.0f * camera->scale_y / 12.0f, 2e-3f));
    const float depth = clip(2) / clip(3);
    assert(Near(camera->depth_offset / (depth - camera->depth_scale), 12.0f, 0.1f));

    float bad[16] = {};
    assert(!ReadCamera(bad));
    for (int i = 0; i < 16; ++i) bad[i] = i % 5 == 0 ? 1.0f : 0.0f; // identity
    assert(!ReadCamera(bad));
    for (float& v : bad) v = std::numeric_limits<float>::quiet_NaN();
    assert(!ReadCamera(bad));
}

int main() {
    TestMode();
    TestCamera();
    std::puts("photo camera: ok");
}
