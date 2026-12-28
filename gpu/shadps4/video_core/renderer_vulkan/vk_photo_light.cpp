// SPDX-License-Identifier: GPL-2.0-or-later
#include "video_core/renderer_vulkan/vk_photo_light.h"

#include <array>
#include <cstdio>
#include <cstdlib>
#include <utility>

#include <fmt/format.h>

#include "video_core/host_shaders/photo_light_comp.h"
#include "video_core/host_shaders/photo_light_ms_comp.h"
#include "video_core/renderer_vulkan/vk_instance.h"
#include "video_core/renderer_vulkan/vk_runtime.h"
#include "video_core/renderer_vulkan/vk_scheduler.h"
#include "video_core/renderer_vulkan/vk_shader_util.h"
#include "video_core/texture_cache/texture_cache.h"

// src/probe.c
extern "C" void runtime_wipeout_restart_photo(void);
extern "C" int runtime_wipeout_photo_frames(int* all);

namespace Vulkan {

namespace {

struct PushConstants {
    std::array<float, 4> position;
    std::array<float, 4> color;
    std::array<float, 2> view_scale;
    std::array<float, 2> depth_param;
    std::array<s32, 2> size;
    s32 mode;
    float shine;
    std::array<float, 2> shadow_param;
    float paint;
    float unused;
    std::array<std::array<float, 4>, 3> to_camera;
};
static_assert(sizeof(PushConstants) == 128); // all that Vulkan promises

} // namespace

PhotoLight::PhotoLight(const Instance& instance_, Scheduler& scheduler_,
                       VideoCore::TextureCache& texture_cache_,
                       VideoCore::BufferCache& buffer_cache, Runtime& runtime_)
    : instance{instance_}, scheduler{scheduler_}, texture_cache{texture_cache_}, runtime{runtime_},
      shadow{instance_, scheduler_, buffer_cache, runtime_}, material{instance_, scheduler_} {
    if (const char* path = std::getenv("GOW3_PHOTO_LIGHT")) {
        file = path;
    }
}

PhotoLight::~PhotoLight() = default;

std::optional<PhotoLight::Settings> PhotoLight::ReadSettings() const {
    FILE* f = std::fopen(file.c_str(), "r");
    if (!f) {
        return std::nullopt;
    }
    Settings s;
    const int fields = std::fscanf(f, "%f %f %f %f %f %f %f %f %d %f %f %f", &s.position[0], &s.position[1],
                                   &s.position[2], &s.color[0], &s.color[1], &s.color[2], &s.range,
                                   &s.half, &s.mode, &s.size, &s.shine, &s.paint);
    std::fclose(f);
    if (fields < 8 || !(s.range > 0.0f) || !(s.half > 0.0f) ||
        !(s.size >= 0.0f) || !(s.shine >= 0.0f) || !(s.paint >= 0.0f)) {
        return std::nullopt;
    }
    return s;
}

void PhotoLight::CreatePipelines() {
    const auto device = instance.GetDevice();
    const std::array<vk::DescriptorSetLayoutBinding, 4> bindings = {{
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
    }};
    desc_layout = Check(device.createDescriptorSetLayoutUnique({
        .flags = vk::DescriptorSetLayoutCreateFlagBits::ePushDescriptorKHR,
        .bindingCount = static_cast<u32>(bindings.size()),
        .pBindings = bindings.data(),
    }));
    const vk::PushConstantRange range{.stageFlags = vk::ShaderStageFlagBits::eCompute,
                                      .offset = 0,
                                      .size = sizeof(PushConstants)};
    pipeline_layout = Check(device.createPipelineLayoutUnique({
        .setLayoutCount = 1,
        .pSetLayouts = &*desc_layout,
        .pushConstantRangeCount = 1,
        .pPushConstantRanges = &range,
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
    mode.OnFrame(paused);
    if (mode.Active() != was_active) {
        std::printf("Photo mode: %s\n", mode.Active() ? "open" : "closed");
        opening.reset();
    }
    // The picture's first frames were lit without some surfaces: take it again.
    const bool known = surfaces > 0 && pending == 0;
    if (known && !surfaces_known) {
        std::printf("Photo light: the surfaces of %u draws are known\n", surfaces);
        runtime_wipeout_restart_photo();
    }
    surfaces_known = known;
    material.OnFrame();
    camera.reset();
    color_id = depth_id = {};
    shadow.Clear();
    unusable_casters = 0;
}

void PhotoLight::Apply() {
    if (!mode.Active()) {
        return;
    }
    if (!color_id || !depth_id || !camera) {
        Report(!color_id || !depth_id ? "off, no scene pass" : "off, no camera");
        return;
    }
    if (!opening) {
        opening = camera;
    }
    const auto settings = ReadSettings();
    if (settings != shown) {
        shown = settings;
        runtime_wipeout_restart_photo();
    }
    if (!settings) {
        Report("off, no light in the file");
        return;
    }
    // The game keeps a finished picture. It is ahead of this thread, so a few frames that still
    // belong to the picture follow after its count is full.
    int all = 0;
    const int frame = runtime_wipeout_photo_frames(&all);
    finished_frames = frame > 0 && frame >= all ? finished_frames + 1 : 0;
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
    if (!pipeline) {
        CreatePipelines();
    }
    auto lamp = opening->ToWorld(settings->position);
    const auto inside = Photo::InsideLamp(frame);
    for (int i = 0; i < 3; ++i) {
        lamp[i] += settings->size * inside[i];
    }
    const auto shadow_param = shadow.Render(*camera, lamp, settings->range);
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
    runtime.Transit(&depth, vk::ImageLayout::eGeneral, vk::PipelineStageFlagBits2::eComputeShader,
                    vk::AccessFlagBits2::eShaderRead);
    runtime.Transit(&color, vk::ImageLayout::eGeneral, vk::PipelineStageFlagBits2::eComputeShader,
                    vk::AccessFlagBits2::eShaderRead | vk::AccessFlagBits2::eShaderWrite);
    runtime.FlushBarriers();
    const vk::ImageView material_view = material.PrepareRead(width, height, depth_samples);

    const auto position = camera->ToView(lamp);
    const auto row = [](const Photo::Vec3& axis) {
        return std::array{axis[0], axis[1], axis[2], 0.0f};
    };
    const PushConstants push{
        .position = {position[0], position[1], position[2], settings->range},
        .color = {settings->color[0], settings->color[1], settings->color[2], settings->half},
        .view_scale = {1.0f / camera->scale_x, 1.0f / camera->scale_y},
        .depth_param = {camera->depth_scale, camera->depth_offset},
        .size = {s32(width), s32(height)},
        .mode = settings->mode,
        .shine = settings->shine,
        .shadow_param = shadow_param,
        .paint = settings->paint,
        .unused = 0.0f,
        .to_camera = {row(camera->right), row(camera->up), row(camera->forward)},
    };
    const vk::DescriptorImageInfo depth_info{.imageView = depth_view,
                                             .imageLayout = vk::ImageLayout::eGeneral};
    const vk::DescriptorImageInfo color_info{.imageView = color_view,
                                             .imageLayout = vk::ImageLayout::eGeneral};
    const vk::DescriptorImageInfo shadow_info = shadow.Map();
    const vk::DescriptorImageInfo material_info{.imageView = material_view,
                                                .imageLayout = vk::ImageLayout::eGeneral};
    const std::array<vk::WriteDescriptorSet, 4> writes = {{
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
         .pImageInfo = &shadow_info},
        {.dstBinding = 3,
         .descriptorCount = 1,
         .descriptorType = vk::DescriptorType::eSampledImage,
         .pImageInfo = &material_info},
    }};
    const auto cmdbuf = scheduler.CommandBuffer();
    cmdbuf.bindPipeline(vk::PipelineBindPoint::eCompute,
                        depth_samples > 1 ? *ms_pipeline : *pipeline);
    cmdbuf.pushDescriptorSetKHR(vk::PipelineBindPoint::eCompute, *pipeline_layout, 0, writes);
    cmdbuf.pushConstants(*pipeline_layout, vk::ShaderStageFlagBits::eCompute, 0, sizeof(push),
                         &push);
    cmdbuf.dispatch((width + 7) / 8, (height + 7) / 8, 1);
    Report(fmt::format("on, {}x{} with {} depth samples, at {:.1f} {:.1f} {:.1f} from the first camera, "
                       "range {}, mode {}, {} shadow casters, {} unusable",
                       width, height, depth_samples, settings->position[0], settings->position[1],
                       settings->position[2], settings->range, settings->mode, shadow.Count(), unusable_casters));
    scheduler.DeferOperation([device, depth_view, color_view] {
        device.destroyImageView(depth_view);
        device.destroyImageView(color_view);
    });
}

} // namespace Vulkan
