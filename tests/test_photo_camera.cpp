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

static void TestCamera() {
    // From a frame capture in photo mode (six digits).
    const float m[16] = {0.00822456f, -0.434249f,   -0.956629f,   -0.95661f,
                         -0.00038293f, 1.42656f,    -0.291232f,   -0.291226f,
                         -0.83876f,   -0.00490937f, -0.00924738f, -0.00924719f,
                         -99.3709f,   24.1288f,     189.907f,     190.903f};
    const auto camera = ReadCamera(m);
    assert(camera);
    assert(Near(Dot(camera->right, camera->up), 0.0f, 1e-3f));
    // The camera's own position has no x, y or distance.
    const auto& p = camera->position;
    for (int c : {0, 1, 3}) {
        assert(Near(p[0] * m[c] + p[1] * m[4 + c] + p[2] * m[8 + c] + m[12 + c], 0.0f, 0.02f));
    }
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
