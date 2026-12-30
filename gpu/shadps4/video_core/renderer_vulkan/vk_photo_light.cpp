// SPDX-License-Identifier: GPL-2.0-or-later
#include "video_core/renderer_vulkan/vk_photo_light.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdio>
#include <utility>

#include <fmt/format.h>

#include "photo_game.h"
#include "photo_page.h"
#include "photo_picture.h"
#include "photo_rewind.h"
#include "video_core/buffer_cache/buffer_cache.h"
#include "video_core/host_shaders/photo_light_comp.h"
#include "video_core/host_shaders/photo_light_ms_comp.h"
#include "video_core/renderer_vulkan/vk_gpu_profiler.h"
#include "video_core/renderer_vulkan/vk_instance.h"
#include "video_core/renderer_vulkan/vk_runtime.h"
#include "video_core/renderer_vulkan/vk_scheduler.h"
#include "video_core/texture_cache/texture_cache.h"

namespace Vulkan {

namespace {

/// The uniform buffer of photo_light.comp.
struct Constants {
    using Vec4 = std::array<float, 4>;
    struct Lamp {
        Vec4 position;                     ///< from the camera, in the world's axes; w: range
        Vec4 color;                        ///< w: shine
        std::array<float, 2> shadow_param; ///< of its map; 0: casts none
        s32 lights;
        float inner;                       ///< cosine at which the beam starts to fade
        Vec4 direction;                    ///< of the beam; w: the cosine at which it ends
        Vec4 half_width;                   ///< of a panel or ring seen whole; w: 1 a panel, 2 a ring
        Vec4 half_height;
    };
    std::array<Lamp, Photo::MaxLamps> lamps;
    std::array<Vec4, 3> axes; ///< the camera's right, up and forward in the world
    std::array<float, 2> view_scale;
    std::array<float, 2> depth_param;
    std::array<s32, 2> size;
    s32 count;
    float scene;
    float brightest;
    std::array<float, 3> unused;
};
static_assert(sizeof(Constants) == 96 * Photo::MaxLamps + 96);

/// About where the game's tone curve ends, in the scene's light. EXPOSURE is 1 in the middle.
float Brightest() {
    float values[5];
    int choices[4];
    const float exposure = runtime_wipeout_photo_settings(values, choices) ? values[4] : 1.0f;
    return 1.6f / std::max(exposure, 0.1f);
}

} // namespace

PhotoLight::PhotoLight(const Instance& instance_, Scheduler& scheduler_,
                       VideoCore::TextureCache& texture_cache_,
                       VideoCore::BufferCache& buffer_cache_, Runtime& runtime_)
    : instance{instance_}, scheduler{scheduler_}, texture_cache{texture_cache_},
      buffer_cache{buffer_cache_}, runtime{runtime_},
      shadow{instance_, scheduler_, buffer_cache_, runtime_}, material{instance_, scheduler_} {}

PhotoLight::~PhotoLight() = default;

bool PhotoLight::WantsCasters() const noexcept {
    return shown.CastsShadows() || PhotoPage::ShowsLights();
}

bool PhotoLight::WantsMaterials() const noexcept {
    return shown.count > 0 || PhotoPage::ShowsLights();
}

void PhotoLight::CreatePipelines() {
    using enum vk::DescriptorType;
    static constexpr std::array Types{eSampledImage, eStorageImage, eCombinedImageSampler, eSampledImage, eUniformBuffer};
    pass.Create(instance.GetDevice(), Types, 0, PHOTO_LIGHT_COMP, PHOTO_LIGHT_MS_COMP);
}

void PhotoLight::Report(std::string state) {
    if (state != reported) {
        reported = std::move(state);
        std::printf("Photo light: %s\n", reported.c_str());
    }
}

void PhotoLight::Prepare() {
    if (!pass.pipeline) {
        CreatePipelines();
    }
    shadow.Prepare();
}

void PhotoLight::Close() {
    shadow.Release();
    material.Release();
    shown = {};
}

void PhotoLight::OnFrame(u32 surfaces, u32 pending, bool blends) {
    // The picture's first frames were lit without some surfaces: take it again.
    const bool all_known = surfaces > 0 && pending == 0;
    if (all_known && !surfaces_known && !PhotoPicture::Moving() && !preview) {
        PictureStarted();
        runtime_wipeout_restart_photo();
    }
    surfaces_known = all_known;
    PhotoPicture::Hold(preview && !winds && blends);
    material.OnFrame();
    shadow.Clear();
}

bool PhotoLight::Moving(const Photo::Camera& camera, int frame, int all, bool changed, bool takes_photo) {
    using namespace std::chrono_literals;
    const auto now = std::chrono::steady_clock::now();
    if (all == 1) { // every frame is a whole picture, as those of a move are
        last_move = now;
        rest = 250ms;
        finished_frames = 0;
        return preview = true;
    }
    if (PhotoPicture::Moving()) { // it starts the picture again itself
        winds = preview = true;
        finished_frames = 0;
        last_camera = camera;
        return true;
    }
    if (std::exchange(winds, false)) {
        preview = false;
        settled = now;
    }
    // While a lamp or the camera moves, and for a rest after it, the game is to show its frames as
    // they are (PhotoPicture::Hold), and starts its picture again once that ends, with all of the
    // photo's frames in full quality.
    const bool finished = frame > 0 && frame >= all;
    // While it blends, the game moves the camera through the shutter time: outside such a rest only
    // the cameras of a picture that has been full for a few frames are compared.
    full_frames = finished ? full_frames + 1 : 0;
    const bool compares = preview ? now - preview_since > 100ms : full_frames > 5;
    const bool turned = compares && !camera.IsNear(last_camera);
    // By the game, for a setting. The restart below is no move; the game needs a few frames to show it.
    const bool restarted = !preview && frame < last_frame && frame < all && now - settled > 250ms;
    last_frame = frame;
    last_camera = camera;
    if (takes_photo) {
        preview = false; // it starts its pictures itself
    } else if (changed || turned || restarted) {
        if (!std::exchange(preview, true)) {
            preview_since = now;
        }
        last_move = now;
        rest = restarted ? 250ms : 2000ms; // what a setting does is to be seen soon
    }
    if (preview && now - last_move > rest) {
        preview = false;
        settled = now;
    }
    // The game keeps a finished picture. It is ahead of this thread, so a few frames that still
    // belong to the picture follow after its count is full.
    finished_frames = finished && !preview ? finished_frames + 1 : 0;
    return preview;
}

void PhotoLight::Apply(const Scene& scene, bool takes_photo) {
    const auto& camera = scene.camera;
    if (!scene.color || !scene.depth || !camera) {
        Report(!scene.color || !scene.depth ? "off, no scene pass" : "off, no camera");
        return;
    }
    const auto wanted = PhotoPage::Lighting();
    // The past that is shown moves as a lamp does.
    const int back = PhotoRewind::Shown();
    const bool wound = back != std::exchange(shown_back, back);
    const bool changed = wanted != shown || wound;
    if (wound) {
        moved_casters = 4; // the game is a few frames ahead of this thread
    }
    if (wanted != shown) {
        shown = wanted;
        if (!shown.Changes()) {
            runtime_wipeout_restart_photo();
        }
    }
    if (!shown.Changes()) {
        preview = false;
        Report("off, no lamp");
        return;
    }
    int all = 0;
    const int frame = runtime_wipeout_photo_frames(&all);
    const bool moving = Moving(*camera, frame, all, changed, takes_photo);
    if (finished_frames > 4) {
        return;
    }
    auto& color = texture_cache.GetImage(scene.color);
    auto& depth = texture_cache.GetImage(scene.depth);
    const u32 width = color.info.size.width, height = color.info.size.height;
    if (color.info.pixel_format != vk::Format::eB10G11R11UfloatPack32 ||
        depth.info.pixel_format != vk::Format::eD32Sfloat || depth.info.size.width != width ||
        depth.info.size.height != height ||
        !(color.usage_flags & vk::ImageUsageFlagBits::eStorage)) {
        Report(fmt::format("off, scene {} {}x{} and depth {} {}x{} are not usable",
                           vk::to_string(color.info.pixel_format), width, height,
                           vk::to_string(depth.info.pixel_format), depth.info.size.width,
                           depth.info.size.height));
        return;
    }
    if (!pass.pipeline) { // a lamp in the frame the tab opened
        CreatePipelines();
    }
    Constants constants{
        .axes = {},
        .view_scale = {1.0f / camera->scale_x, 1.0f / camera->scale_y},
        .depth_param = {camera->depth_scale, camera->depth_offset},
        .size = {s32(width), s32(height)},
        .count = shown.count,
        .scene = shown.scene,
        .brightest = Brightest(),
        .unused = {},
    };
    const std::array axes{camera->right, camera->up, camera->forward};
    for (int i = 0; i < 3; ++i) {
        constants.axes[i] = {axes[i][0], axes[i][1], axes[i][2], 0.0f};
    }
    std::array<std::optional<PhotoShadow::Source>, Photo::MaxLamps> views;
    for (int n = 0; n < shown.count; ++n) {
        // One that sweeps is shown at its end while something moves.
        const Photo::Lamp lamp = moving ? shown.lamps[n] : Photo::OnSweep(shown.lamps[n], frame, all);
        auto position = lamp.position;
        auto& out = constants.lamps[n];
        // The frames of a picture at rest make up the lamp's shape. One that moves has a single frame.
        const auto inside = moving ? Photo::Vec3{} : Photo::OnLamp(lamp, frame);
        if (moving && lamp.shape != Photo::Lamp::Ball) {
            const auto &w = lamp.half_width, &h = lamp.half_height;
            out.half_width = {w[0], w[1], w[2], float(lamp.shape)};
            out.half_height = {h[0], h[1], h[2], 0.0f};
        }
        for (int i = 0; i < 3; ++i) {
            position[i] += inside[i];
            out.position[i] = position[i] - camera->position[i];
            out.color[i] = lamp.color[i];
        }
        out.position[3] = lamp.range;
        out.color[3] = lamp.shine;
        out.lights = lamp.lights;
        out.inner = lamp.inner;
        out.direction = {lamp.direction[0], lamp.direction[1], lamp.direction[2], lamp.outer};
        if (lamp.shadows) {
            out.shadow_param = PhotoShadow::DepthParam(lamp.range);
            views[n] = {.position = position, .range = lamp.range, .frame = moving ? 0 : frame};
        }
    }
    if (moved_casters > 0) {
        --moved_casters;
        shadow.Forget();
    }
    shadow.Render(std::span{views}.first(shown.count));
    // The scene's samples become one a pixel here, as they do when the game's next pass reads it.
    runtime.SetBackingSamples(&color, 1);
    const u32 depth_samples = depth.backing->num_samples;
    const auto device = instance.GetDevice();
    const vk::ImageView depth_view = PhotoCompute::View(device, depth, vk::ImageAspectFlagBits::eDepth);
    const vk::ImageView color_view = PhotoCompute::View(device, color, vk::ImageAspectFlagBits::eColor);

    scheduler.EndRendering();
    runtime.Transit(&depth, vk::ImageLayout::eShaderReadOnlyOptimal,
                    vk::PipelineStageFlagBits2::eComputeShader, vk::AccessFlagBits2::eShaderRead);
    runtime.Transit(&color, vk::ImageLayout::eGeneral, vk::PipelineStageFlagBits2::eComputeShader,
                    vk::AccessFlagBits2::eShaderRead | vk::AccessFlagBits2::eShaderWrite);
    runtime.FlushBarriers();
    const vk::ImageView material_view = material.PrepareRead(width, height, depth_samples);

    auto& stream = buffer_cache.GetStreamBuffer();
    const u64 offset = stream.Copy(&constants, sizeof(constants), instance.UniformMinAlignment());
    if (auto* profiler = GpuProfiler::Get()) {
        profiler->Mark(0x7068'6f74'6f02ull, [] { return "photo mode: lamps"; });
    }
    // Runs on the recording thread, so it owns all it uses.
    scheduler.Record([=, uniforms = stream.Handle(), maps = shadow.Maps(), layout = *pass.layout,
                      pipeline = pass.For(depth_samples)](vk::CommandBuffer cmdbuf) {
        using enum vk::DescriptorType;
        const vk::DescriptorBufferInfo buffer{uniforms, offset, sizeof(Constants)};
        const vk::DescriptorImageInfo depth_info{{}, depth_view, vk::ImageLayout::eShaderReadOnlyOptimal};
        const vk::DescriptorImageInfo color_info{{}, color_view, vk::ImageLayout::eGeneral};
        const vk::DescriptorImageInfo material_info{{}, material_view, vk::ImageLayout::eShaderReadOnlyOptimal};
        const std::array writes{
            PhotoCompute::Write(0, eSampledImage, depth_info),    PhotoCompute::Write(1, eStorageImage, color_info),
            PhotoCompute::Write(2, eCombinedImageSampler, maps),  PhotoCompute::Write(3, eSampledImage, material_info),
            PhotoCompute::Write(4, eUniformBuffer, buffer),
        };
        cmdbuf.bindPipeline(vk::PipelineBindPoint::eCompute, pipeline);
        cmdbuf.pushDescriptorSetKHR(vk::PipelineBindPoint::eCompute, layout, 0, writes);
        cmdbuf.dispatch((width + 7) / 8, (height + 7) / 8, 1);
    });
    Report("on");
    scheduler.DeferOperation([device, depth_view, color_view] {
        device.destroyImageView(depth_view);
        device.destroyImageView(color_view);
    });
}

} // namespace Vulkan
