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
        Vec4 color;
        std::array<float, 2> shadow_param; ///< of its map; 0: casts none
        float inner;                       ///< cosine at which the beam starts to fade
        float unused;
        Vec4 direction;                    ///< of the beam; w: the cosine at which it ends
    };
    std::array<Lamp, Photo::MaxLamps> lamps;
    std::array<Vec4, 3> axes; ///< the camera's right, up and forward in the world
    std::array<float, 2> view_scale;
    std::array<float, 2> depth_param;
    std::array<s32, 2> size;
    s32 count;
    float scene;
    float brightest;
    s32 map_apart; ///< the lamp with shadows that has it, or -1
    std::array<float, 2> unused;
};
static_assert(sizeof(Constants) == 64 * Photo::MaxLamps + 96);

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
      shadow{instance_, scheduler_, buffer_cache_, runtime_} {}

PhotoLight::~PhotoLight() = default;

bool PhotoLight::WantsCasters() const noexcept {
    return shown.CastsShadows() || PhotoPage::ShowsLights();
}

void PhotoLight::CreatePipelines() {
    using enum vk::DescriptorType;
    static constexpr std::array Types{eSampledImage, eStorageImage, eCombinedImageSampler, eUniformBuffer,
                                      eCombinedImageSampler};
    pass.Create(instance.GetDevice(), Types, 0, PHOTO_LIGHT_COMP, PHOTO_LIGHT_MS_COMP);
}

void PhotoLight::Report(std::string state) {
    if (state != reported) {
        reported = std::move(state);
        std::printf("Photo light: %s\n", reported.c_str());
    }
}

void PhotoLight::Prepare(bool lamps) {
    if (!passes.valid()) {
        passes = std::async(std::launch::async, [this] {
            CreatePipelines();
        });
    }
    if (lamps) {
        shadow.Prepare();
    }
}

void PhotoLight::Close() {
    shadow.Release();
    shown = {};
}

void PhotoLight::OnFrame(bool blends) {
    PhotoPicture::Hold(preview && blends);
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
    const bool changed = wanted != shown;
    if (changed) {
        shown = wanted;
        if (!shown.Changes()) {
            PhotoPicture::Restart();
        }
    }
    if (!shown.Changes()) {
        preview = false;
        Report("off, no lamp");
        return;
    }
    int all = 0;
    const int frame = runtime_wipeout_photo_frames(&all);
    const bool moves = Moving(*camera, frame, all, changed, takes_photo);
    // What is drawn after a picture is finished is not seen, but the game sets its exposure by it, and
    // the next picture starts with that: the lamps stay lit, as simply as in a move.
    const bool moving = moves || finished_frames > 4;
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
    Prepare(false); // a lamp in the frame photo mode opened
    passes.wait();
    Constants constants{
        .axes = {},
        .view_scale = {1.0f / camera->scale_x, 1.0f / camera->scale_y},
        .depth_param = {camera->depth_scale, camera->depth_offset},
        .size = {s32(width), s32(height)},
        .count = shown.count,
        .scene = shown.scene,
        .brightest = Brightest(),
        .map_apart = -1,
        .unused = {},
    };
    const std::array axes{camera->right, camera->up, camera->forward};
    for (int i = 0; i < 3; ++i) {
        constants.axes[i] = {axes[i][0], axes[i][1], axes[i][2], 0.0f};
    }
    const auto inside = Photo::InsideLamp(moving ? 0 : frame);
    std::vector<PhotoShadow::Source> views; ///< of the lamps with shadows, as photo_light.comp counts them
    for (int n = 0; n < shown.count; ++n) {
        const Photo::Lamp& lamp = shown.lamps[n];
        auto position = lamp.position;
        auto& out = constants.lamps[n];
        for (int i = 0; i < 3; ++i) {
            position[i] += lamp.size * inside[i];
            out.position[i] = position[i] - camera->position[i];
            out.color[i] = lamp.color[i];
        }
        out.position[3] = lamp.range;
        out.inner = lamp.inner;
        out.direction = {lamp.direction[0], lamp.direction[1], lamp.direction[2], lamp.outer};
        if (lamp.shadows) {
            out.shadow_param = PhotoShadow::DepthParam(lamp.range);
            views.push_back({.position = position, .range = lamp.range, .frame = moving ? 0 : frame});
        }
    }
    shadow.Render(views);
    constants.map_apart = shadow.Apart();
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

    auto& stream = buffer_cache.GetStreamBuffer();
    const u64 offset = stream.Copy(&constants, sizeof(constants), instance.UniformMinAlignment());
    if (auto* profiler = GpuProfiler::Get()) {
        profiler->Mark(0x7068'6f74'6f02ull, [] { return "photo mode: lamps"; });
    }
    // Runs on the recording thread, so it owns all it uses.
    scheduler.Record([=, uniforms = stream.Handle(), maps = shadow.Maps(), apart = shadow.MapApart(), layout = *pass.layout,
                      pipeline = pass.For(depth_samples)](vk::CommandBuffer cmdbuf) {
        PhotoCompute::Run(cmdbuf, layout, pipeline,
                          {PhotoCompute::Sampled(depth_view), PhotoCompute::Storage(color_view),
                           {vk::DescriptorType::eCombinedImageSampler, maps},
                           {vk::DescriptorType::eUniformBuffer, {}, {uniforms, offset, sizeof(Constants)}},
                           {vk::DescriptorType::eCombinedImageSampler, apart}},
                          {}, width, height);
    });
    Report("on");
    scheduler.DeferOperation([device, depth_view, color_view] {
        device.destroyImageView(depth_view);
        device.destroyImageView(color_view);
    });
}

} // namespace Vulkan
