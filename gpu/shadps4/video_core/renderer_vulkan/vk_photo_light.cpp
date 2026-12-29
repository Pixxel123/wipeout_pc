// SPDX-License-Identifier: GPL-2.0-or-later
#include "video_core/renderer_vulkan/vk_photo_light.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdio>
#include <utility>

#include <fmt/format.h>

#include "gow3_overlay.h"
#include "photo_page.h"
#include "photo_rewind.h"
#include "video_core/buffer_cache/buffer_cache.h"
#include "video_core/host_shaders/photo_light_comp.h"
#include "video_core/host_shaders/photo_light_ms_comp.h"
#include "video_core/renderer_vulkan/vk_gpu_profiler.h"
#include "video_core/renderer_vulkan/vk_instance.h"
#include "video_core/renderer_vulkan/vk_runtime.h"
#include "video_core/renderer_vulkan/vk_scheduler.h"
#include "video_core/renderer_vulkan/vk_shader_util.h"
#include "video_core/texture_cache/texture_cache.h"

// src/probe.c
extern "C" int runtime_wipeout_photo_open(void);
extern "C" void runtime_wipeout_restart_photo(void);
extern "C" void runtime_wipeout_set_photo_roll(float degrees);
extern "C" int runtime_wipeout_photo_frames(int* all);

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
    };
    std::array<Lamp, Photo::MaxLamps> lamps;
    std::array<Vec4, 3> axes; ///< the camera's right, up and forward in the world
    std::array<float, 2> view_scale;
    std::array<float, 2> depth_param;
    std::array<s32, 2> size;
    s32 count;
    float scene;
};
static_assert(sizeof(Constants) == 64 * Photo::MaxLamps + 80);

} // namespace

PhotoLight::PhotoLight(const Instance& instance_, Scheduler& scheduler_,
                       VideoCore::TextureCache& texture_cache_,
                       VideoCore::BufferCache& buffer_cache_, Runtime& runtime_)
    : instance{instance_}, scheduler{scheduler_}, texture_cache{texture_cache_},
      buffer_cache{buffer_cache_}, runtime{runtime_},
      shadow{instance_, scheduler_, buffer_cache_, runtime_}, material{instance_, scheduler_} {}

PhotoLight::~PhotoLight() = default;

bool PhotoLight::Enabled() noexcept {
    // Not in the constructor: the game may not be loaded then.
    int all = 0;
    return known || (known = runtime_wipeout_photo_frames(&all) >= 0);
}

bool PhotoLight::WantsCasters() const noexcept {
    return mode.Active() && (shown.CastsShadows() || PhotoPage::ShowsLights());
}

bool PhotoLight::WantsMaterials() const noexcept {
    return mode.Active() && (shown.count > 0 || PhotoPage::ShowsLights());
}

void PhotoLight::CreatePipelines() {
    const auto device = instance.GetDevice();
    const std::array<vk::DescriptorSetLayoutBinding, 5> bindings = {{
        {.binding = 0,
         .descriptorType = vk::DescriptorType::eSampledImage,
         .descriptorCount = 1,
         .stageFlags = vk::ShaderStageFlagBits::eCompute},
        {.binding = 1,
         .descriptorType = vk::DescriptorType::eStorageImage,
         .descriptorCount = 1,
         .stageFlags = vk::ShaderStageFlagBits::eCompute},
        {.binding = 2,
         .descriptorType = vk::DescriptorType::eCombinedImageSampler,
         .descriptorCount = 1,
         .stageFlags = vk::ShaderStageFlagBits::eCompute},
        {.binding = 3,
         .descriptorType = vk::DescriptorType::eSampledImage,
         .descriptorCount = 1,
         .stageFlags = vk::ShaderStageFlagBits::eCompute},
        {.binding = 4,
         .descriptorType = vk::DescriptorType::eUniformBuffer,
         .descriptorCount = 1,
         .stageFlags = vk::ShaderStageFlagBits::eCompute},
    }};
    desc_layout = Check(device.createDescriptorSetLayoutUnique({
        .flags = vk::DescriptorSetLayoutCreateFlagBits::ePushDescriptorKHR,
        .bindingCount = static_cast<u32>(bindings.size()),
        .pBindings = bindings.data(),
    }));
    pipeline_layout = Check(device.createPipelineLayoutUnique({
        .setLayoutCount = 1,
        .pSetLayouts = &*desc_layout,
    }));
    const auto create = [&](vk::ShaderModule module) {
        auto result = Check(device.createComputePipelineUnique(
            {}, vk::ComputePipelineCreateInfo{
                    .stage = {.stage = vk::ShaderStageFlagBits::eCompute,
                              .module = module,
                              .pName = "main"},
                    .layout = *pipeline_layout,
                }));
        device.destroyShaderModule(module);
        return result;
    };
    pipeline = create(CompileSPV(PHOTO_LIGHT_COMP, device));
    ms_pipeline = create(CompileSPV(PHOTO_LIGHT_MS_COMP, device));
}

void PhotoLight::Report(std::string state) {
    if (state != reported) {
        reported = std::move(state);
        std::printf("Photo light: %s\n", reported.c_str());
    }
}

void PhotoLight::OnFrame(bool paused, u32 surfaces, u32 pending) {
    const bool was_active = mode.Active();
    mode.OnFrame(paused, runtime_wipeout_photo_open() != 0);
    if (mode.Active() != was_active) {
        std::printf("Photo mode: %s\n", mode.Active() ? "open" : "closed");
        shadow.Forget();
        PhotoPage::Clear();
    }
    PhotoPage::SetScene(mode.Shown(), camera);
    if (mode.Active() && PhotoPage::ShowsLights()) {
        if (!pipeline) {
            CreatePipelines();
        }
        shadow.Prepare();
    }
    if (const auto roll = PhotoPage::TakeRoll(); roll && mode.Shown()) {
        runtime_wipeout_set_photo_roll(float(*roll));
        runtime_wipeout_restart_photo();
    }
    TakePhoto();
    // The picture's first frames were lit without some surfaces: take it again.
    const bool all_known = surfaces > 0 && pending == 0;
    if (all_known && !surfaces_known) {
        std::printf("Photo light: the surfaces of %u draws are known\n", surfaces);
        if (!PhotoRewind::Moving() && !preview) {
            settled = std::chrono::steady_clock::now(); // no move of a lamp
            runtime_wipeout_restart_photo();
        }
    }
    surfaces_known = all_known;
    PhotoRewind::Hold(preview && !winds && !shot.Active() && mode.Shown());
    material.OnFrame();
    camera.reset();
    color_id = depth_id = {};
    shadow.Clear();
}

std::array<float, 2> PhotoLight::Shift(VideoCore::ImageId depth) const {
    if (!shot.Active() || !depth || depth != depth_id) {
        return {};
    }
    return Photo::ToScene(shot.Shift(), texture_cache.GetImage(depth).info.size.width);
}

void PhotoLight::StopShot() {
    if (shot.Active()) {
        shot.Stop();
        Photo::wanted_part = -1;
    }
}

void PhotoLight::ShowShot() {
    PhotoPage::SetTakesPhoto(shot.Active());
    Photo::whole_picture.store(shot.Active(), std::memory_order_relaxed);
}

void PhotoLight::TakePhoto() {
    if (PhotoPage::TakePhoto() && mode.Shown()) {
        shot.Start();
        (void)PhotoPage::CancelsPhoto(); // Circle of before
    } else if (!mode.Shown()) {
        StopShot();
    } else if (shot.Active() && PhotoPage::CancelsPhoto()) {
        StopShot();
        PhotoPage::ShowPhotoNote("NO PHOTO TAKEN", 2000);
        runtime_wipeout_restart_photo();
    }
    ShowShot();
    if (shot.Active() && PhotoRewind::Moving()) {
        PhotoRewind::Settle(); // the shot starts its pictures itself, from the next frame on
        return;
    }
    int all = 0;
    const int frame = runtime_wipeout_photo_frames(&all);
    const bool taking = shot.Active();
    PhotoPage::SetPhotoProgress(shot.Progress(all));
    switch (shot.OnFrame(frame > 0 && frame >= all, Photo::wanted_part.load() < 0)) {
    case Photo::Shot::Step::Restart:
        settled = std::chrono::steady_clock::now(); // no move of a lamp
        runtime_wipeout_restart_photo();
        break;
    case Photo::Shot::Step::Capture:
        Photo::wanted_part = shot.Part();
        break;
    case Photo::Shot::Step::Failed:
        Photo::wanted_part = -1;
        PhotoPage::ShowPhotoNote("PHOTO FAILED", 3000);
        break;
    default:
        if (taking && !shot.Active()) {
            PhotoPage::ShowPhotoNote("SAVING PHOTO", 30000); // until it is saved
        }
        break;
    }
    ShowShot();
}

bool PhotoLight::Moving(int frame, int all, bool changed) {
    using namespace std::chrono_literals;
    const auto now = std::chrono::steady_clock::now();
    if (all == 1) { // every frame is a whole picture, as those of a move are
        last_move = now;
        rest = 250ms;
        finished_frames = 0;
        return preview = true;
    }
    if (PhotoRewind::Moving()) { // which starts the picture again itself
        winds = preview = true;
        finished_frames = 0;
        last_camera = *camera;
        return true;
    }
    if (std::exchange(winds, false)) {
        preview = false;
        settled = now;
    }
    // While a lamp or the camera moves, and for a rest after it, the game is to show its frames as
    // they are (PhotoRewind::Hold), and starts its picture again once that ends, with all of the
    // photo's frames in full quality.
    const bool finished = frame > 0 && frame >= all;
    // While it blends, the game moves the camera through the shutter time: outside such a rest only
    // the cameras of a picture that has been full for a few frames are compared.
    full_frames = finished ? full_frames + 1 : 0;
    const bool compares = preview ? now - preview_since > 100ms : full_frames > 5;
    const bool turned = compares && !camera->IsNear(last_camera);
    // By the game, for a setting. The restart below is no move; the game needs a few frames to show it.
    const bool restarted = !preview && frame < last_frame && frame < all && now - settled > 250ms;
    last_frame = frame;
    last_camera = *camera;
    if (shot.Active()) {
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

void PhotoLight::Apply() {
    if (!mode.Active()) {
        return;
    }
    if (!color_id || !depth_id || !camera) {
        Report(!color_id || !depth_id ? "off, no scene pass" : "off, no camera");
        return;
    }
    const auto wanted = PhotoPage::Lighting();
    // The past that is shown moves as a lamp does.
    const int back = PhotoRewind::Shown();
    const bool changed = wanted != shown || back != std::exchange(shown_back, back);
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
    const bool moving = Moving(frame, all, changed);
    if (finished_frames > 4) {
        return;
    }
    auto& color = texture_cache.GetImage(color_id);
    auto& depth = texture_cache.GetImage(depth_id);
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
    if (!pipeline) { // a lamp in the frame the tab opened
        CreatePipelines();
    }
    Constants constants{
        .axes = {},
        .view_scale = {1.0f / camera->scale_x, 1.0f / camera->scale_y},
        .depth_param = {camera->depth_scale, camera->depth_offset},
        .size = {s32(width), s32(height)},
        .count = shown.count,
        .scene = shown.scene,
    };
    const std::array axes{camera->right, camera->up, camera->forward};
    for (int i = 0; i < 3; ++i) {
        constants.axes[i] = {axes[i][0], axes[i][1], axes[i][2], 0.0f};
    }
    const auto inside = Photo::InsideLamp(moving ? 0 : frame);
    std::array<std::optional<PhotoShadow::Source>, Photo::MaxLamps> views;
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
        out.color[3] = lamp.shine;
        out.lights = lamp.lights;
        out.inner = lamp.inner;
        out.direction = {lamp.direction[0], lamp.direction[1], lamp.direction[2], lamp.outer};
        if (lamp.shadows) {
            out.shadow_param = PhotoShadow::DepthParam(lamp.range);
            views[n] = {.position = position, .range = lamp.range, .frame = moving ? 0 : frame};
        }
    }
    shadow.Render(std::span{views}.first(shown.count));
    // The scene's samples become one a pixel here, as they do when the game's next pass reads it.
    runtime.SetBackingSamples(&color, 1);
    const u32 depth_samples = depth.backing->num_samples;
    const auto device = instance.GetDevice();
    const auto view = [&](const VideoCore::Image& image, vk::ImageAspectFlags aspect) {
        return Check(device.createImageView({
            .image = image.GetImage(),
            .viewType = vk::ImageViewType::e2D,
            .format = image.info.pixel_format,
            .subresourceRange = {aspect, 0, 1, 0, 1},
        }));
    };
    const vk::ImageView depth_view = view(depth, vk::ImageAspectFlagBits::eDepth);
    const vk::ImageView color_view = view(color, vk::ImageAspectFlagBits::eColor);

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
    scheduler.Record([=, uniforms = stream.Handle(), maps = shadow.Maps(), layout = *pipeline_layout,
                      program = depth_samples > 1 ? *ms_pipeline
                                                  : *pipeline](vk::CommandBuffer cmdbuf) {
        const vk::DescriptorBufferInfo buffer_info{uniforms, offset, sizeof(Constants)};
        const vk::DescriptorImageInfo depth_info{.imageView = depth_view,
                                                 .imageLayout = vk::ImageLayout::eShaderReadOnlyOptimal};
        const vk::DescriptorImageInfo color_info{.imageView = color_view,
                                                 .imageLayout = vk::ImageLayout::eGeneral};
        const vk::DescriptorImageInfo material_info{.imageView = material_view,
                                                    .imageLayout = vk::ImageLayout::eShaderReadOnlyOptimal};
        const std::array<vk::WriteDescriptorSet, 5> writes = {{
            {.dstBinding = 0,
             .descriptorCount = 1,
             .descriptorType = vk::DescriptorType::eSampledImage,
             .pImageInfo = &depth_info},
            {.dstBinding = 1,
             .descriptorCount = 1,
             .descriptorType = vk::DescriptorType::eStorageImage,
             .pImageInfo = &color_info},
            {.dstBinding = 2,
             .descriptorCount = 1,
             .descriptorType = vk::DescriptorType::eCombinedImageSampler,
             .pImageInfo = &maps},
            {.dstBinding = 3,
             .descriptorCount = 1,
             .descriptorType = vk::DescriptorType::eSampledImage,
             .pImageInfo = &material_info},
            {.dstBinding = 4,
             .descriptorCount = 1,
             .descriptorType = vk::DescriptorType::eUniformBuffer,
             .pBufferInfo = &buffer_info},
        }};
        cmdbuf.bindPipeline(vk::PipelineBindPoint::eCompute, program);
        cmdbuf.pushDescriptorSetKHR(vk::PipelineBindPoint::eCompute, layout, 0, writes);
        cmdbuf.dispatch((width + 7) / 8, (height + 7) / 8, 1);
    });
    Report(fmt::format("on, {}x{} with {} depth samples, {} lamps, the game's light at {}",
                       width, height, depth_samples, shown.count, shown.scene));
    scheduler.DeferOperation([device, depth_view, color_view] {
        device.destroyImageView(depth_view);
        device.destroyImageView(color_view);
    });
}

} // namespace Vulkan
