// SPDX-License-Identifier: GPL-2.0-or-later
// The camera of the scene in WipEout's photo mode (vk_photo_camera.h). No game or device needed.
#include <algorithm>
#include <cassert>
#include <cmath>
#include <cstdio>
#include <limits>

#include "video_core/renderer_vulkan/vk_photo_camera.h"
#include "video_core/renderer_vulkan/vk_photo_lamps.h"

using namespace Vulkan::Photo;

static bool Near(float a, float b, float eps) { return std::abs(a - b) < eps; }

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
    // The same, mirrored in water.
    float mirrored[16];
    std::copy(m, m + 16, mirrored);
    for (int i : {1, 5, 9, 13}) {
        mirrored[i] = -m[i];
    }
    assert(!ReadCamera(mirrored));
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
    // The game's clip space is -1 to 1: the viewport stores half of it, moved by a half.
    auto stored = *camera;
    stored.ApplyViewport(0.5f, 0.5f);
    const float stored_depth = depth * 0.5f + 0.5f;
    assert(Near(stored.depth_offset / (stored_depth - stored.depth_scale), 12.0f, 0.1f));

    float bad[16] = {};
    assert(!ReadCamera(bad));
    for (int i = 0; i < 16; ++i) bad[i] = i % 5 == 0 ? 1.0f : 0.0f; // identity
    assert(!ReadCamera(bad));
    for (float& v : bad) v = std::numeric_limits<float>::quiet_NaN();
    assert(!ReadCamera(bad));
}

static void TestFromOrigin() {
    const Vec3 origin{10, 20, 30};
    // A quarter turn about y, moved: x becomes -z and z becomes x.
    const Model model{0, 0, -1, 0, 0, 1, 0, 0, 1, 0, 0, 0, 12, 21, 33, 1};
    const auto rows = FromOrigin(origin, model);
    const float vertex[4] = {2, 3, 5, 1}; // world (17, 24, 31)
    const float expected[3] = {7, 4, 1};
    for (int i = 0; i < 3; ++i) {
        float sum = 0;
        for (int c = 0; c < 4; ++c) {
            sum += rows[i][c] * vertex[c];
        }
        assert(Near(sum, expected[i], 1e-4f));
    }
    const auto still = FromOrigin(origin, Unmoved); // a vertex already in world space
    assert(Near(still[2][0] * 17 + still[2][1] * 24 + still[2][2] * 31 + still[2][3], 1, 1e-4f));
}

static void TestIsNear() {
    Camera a;
    a.right = {1, 0, 0};
    a.up = {0, 1, 0};
    a.position = {100, 20, 30};
    Camera b = a;
    b.position[0] += 1e-4f;
    assert(a.IsNear(b));
    b.position[0] += 0.05f;
    assert(!a.IsNear(b));
    b = a;
    b.right = {0.99999f, 0, 0.002f}; // a tenth of a degree
    assert(!a.IsNear(b) && !a.IsNear(Camera{}));
}

static void TestInsideLamp() {
    const Vec3 first = InsideLamp(0), unknown = InsideLamp(-1);
    Vec3 mean{};
    float farthest = 0;
    for (int n = 0; n < 42; ++n) {
        const Vec3 p = InsideLamp(n);
        assert(Dot(p, p) <= 1.0001f);
        farthest = std::max(farthest, Dot(p, p));
        for (int i = 0; i < 3; ++i) mean[i] += p[i] / 42;
    }
    assert(Dot(first, first) == 0.0f && Dot(unknown, unknown) == 0.0f);
    assert(farthest > 0.9f);
    assert(std::sqrt(Dot(mean, mean)) < 0.03f);
}

// A lamp keeps its place before a camera that moves and turns, as in the shutter time.
static void TestTakenAlong() {
    Camera rest{}, now{};
    rest.right = {1, 0, 0}, rest.up = {0, 1, 0}, rest.forward = {0, 0, 1};
    rest.position = {10, 2, -5};
    now.right = {0, 0, -1}, now.up = {0, 1, 0}, now.forward = {1, 0, 0};
    now.position = {30, 3, 8};
    Lamp lamp{};
    lamp.position = {11, 4, 0};
    lamp.direction = {0, 0, 1};
    lamp.half_width = {2, 0, 0};
    lamp.half_height = {0, 1, 0};
    const auto same = [](const Vec3& a, const Vec3& b) {
        const Vec3 d = Plus(a, b, -1.0f);
        return Dot(d, d) < 1e-8f;
    };
    const Lamp taken = TakenAlong(lamp, rest, now);
    assert(same(now.ToView(taken.position), rest.ToView(lamp.position)));
    assert(same(taken.position, {35, 5, 7}));
    assert(same(taken.direction, {1, 0, 0}) && same(taken.half_width, {0, 0, -2}));
    assert(same(taken.half_height, {0, 1, 0}));
    assert(same(TakenAlong(lamp, rest, rest).position, lamp.position));
}

void TestEngine() {
    assert(!FindEngineDraw(BlurPass));
    std::array<float, 12> flame{1, 1, 1, 2, 0, 0, 0, 1}, glow{1, 1, 10, 1, 0.5f, 1, 1, 1};
    std::array<float, 20> flare;
    flare.fill(1.5f);
    FindEngineDraw(0x42e3831a)->Scale(flame.data(), 4.0f);
    FindEngineDraw(0x1a743e4e)->Scale(glow.data(), 0.5f);
    FindEngineDraw(0xa47c9371)->Scale(flare.data(), 0.0f);
    assert((flame == std::array<float, 12>{1, 1, 1, 8, 0, 0, 0, 1}));
    assert((glow == std::array<float, 12>{1, 1, 5, 1, 0.25f, 0.5f, 0.5f, 1}));
    assert(flare[16] == 1.5f && flare[17] == 0.0f && flare[18] == 1.5f);
}

int main() {
    TestEngine();
    TestIsNear();
    TestTakenAlong();
    TestInsideLamp();
    TestFromOrigin();
    TestCamera();
    std::puts("photo camera: ok");
}
