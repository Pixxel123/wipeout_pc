// SPDX-License-Identifier: GPL-2.0-or-later
#include "video_core/renderer_vulkan/vk_photo_depth.h"

#include <algorithm>
#include <array>

#include "photo_page.h"
#include "video_core/host_shaders/photo_depth_comp.h"
#include "video_core/host_shaders/photo_depth_ms_comp.h"
#include "video_core/renderer_vulkan/vk_instance.h"
#include "video_core/renderer_vulkan/vk_runtime.h"
#include "video_core/renderer_vulkan/vk_scheduler.h"
#include "video_core/renderer_vulkan/vk_shader_util.h"

namespace Vulkan {

namespace {

constexpr s32 MaxWidth = 960, MaxHeight = 540; ///< of the result, a quarter of the scene

/// The push constants of photo_depth.comp.
struct Constants {
    std::array<s32, 2> size;
    std::array<float, 2> depth_param;
};

} // namespace

void PhotoDepth::CreatePipelines() {
    const auto device = instance.GetDevice();
    const std::array<vk::DescriptorSetLayoutBinding, 2> bindings = {{
        {.binding = 0,
         .descriptorType = vk::DescriptorType::eSampledImage,
         .descriptorCount = 1,
         .stageFlags = vk::ShaderStageFlagBits::eCompute},
        {.binding = 1,
         .descriptorType = vk::DescriptorType::eStorageBuffer,
         .descriptorCount = 1,
         .stageFlags = vk::ShaderStageFlagBits::eCompute},
    }};
    desc_layout = Check(device.createDescriptorSetLayoutUnique({
        .flags = vk::DescriptorSetLayoutCreateFlagBits::ePushDescriptorKHR,
        .bindingCount = static_cast<u32>(bindings.size()),
        .pBindings = bindings.data(),
    }));
    const vk::PushConstantRange constants{vk::ShaderStageFlagBits::eCompute, 0, sizeof(Constants)};
    pipeline_layout = Check(device.createPipelineLayoutUnique({
        .setLayoutCount = 1,
        .pSetLayouts = &*desc_layout,
        .pushConstantRangeCount = 1,
        .pPushConstantRanges = &constants,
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
    pipeline = create(CompileSPV(PHOTO_DEPTH_COMP, device));
    ms_pipeline = create(CompileSPV(PHOTO_DEPTH_MS_COMP, device));
}

void PhotoDepth::Read(VideoCore::Image& depth, const Photo::Camera& camera) {
    const Constants constants{
        .size = {std::min(s32(depth.info.size.width) / 4, MaxWidth), std::min(s32(depth.info.size.height) / 4, MaxHeight)},
        .depth_param = {camera.depth_scale, camera.depth_offset},
    };
    const s32 width = constants.size[0], height = constants.size[1];
    if (depth.info.pixel_format != vk::Format::eD32Sfloat || s32(depth.info.size.width) > MaxWidth * 4 + 3 ||
        s32(depth.info.size.height) > MaxHeight * 4 + 3 || width <= 0 || height <= 0) {
        return;
    }
    if (!pipeline) {
        CreatePipelines();
        distances = std::make_shared<VideoCore::Buffer>(instance, 0, u64(MaxWidth) * MaxHeight * sizeof(float),
                                                        VideoCore::MemoryType::HostCached, "photo mode: distances");
    }
    const auto device = instance.GetDevice();
    const vk::ImageView view = Check(device.createImageView({
        .image = depth.GetImage(),
        .viewType = vk::ImageViewType::e2D,
        .format = depth.info.pixel_format,
        .subresourceRange = {vk::ImageAspectFlagBits::eDepth, 0, 1, 0, 1},
    }));
    scheduler.EndRendering();
    runtime.Transit(&depth, vk::ImageLayout::eShaderReadOnlyOptimal,
                    vk::PipelineStageFlagBits2::eComputeShader, vk::AccessFlagBits2::eShaderRead);
    runtime.FlushBarriers();
    // Runs on the recording thread, so it owns all it uses.
    scheduler.Record([=, buffer = distances->Handle(), layout = *pipeline_layout,
                      program = depth.backing->num_samples > 1 ? *ms_pipeline
                                                               : *pipeline](vk::CommandBuffer cmdbuf) {
        const vk::DescriptorImageInfo depth_info{.imageView = view,
                                                 .imageLayout = vk::ImageLayout::eShaderReadOnlyOptimal};
        const vk::DescriptorBufferInfo buffer_info{buffer, 0, VK_WHOLE_SIZE};
        const std::array<vk::WriteDescriptorSet, 2> writes = {{
            {.dstBinding = 0,
             .descriptorCount = 1,
             .descriptorType = vk::DescriptorType::eSampledImage,
             .pImageInfo = &depth_info},
            {.dstBinding = 1,
             .descriptorCount = 1,
             .descriptorType = vk::DescriptorType::eStorageBuffer,
             .pBufferInfo = &buffer_info},
        }};
        cmdbuf.bindPipeline(vk::PipelineBindPoint::eCompute, program);
        cmdbuf.pushDescriptorSetKHR(vk::PipelineBindPoint::eCompute, layout, 0, writes);
        cmdbuf.pushConstants(layout, vk::ShaderStageFlagBits::eCompute, 0, sizeof(constants), &constants);
        cmdbuf.dispatch((width + 7) / 8, (height + 7) / 8, 1);
        const vk::MemoryBarrier2 written{
            .srcStageMask = vk::PipelineStageFlagBits2::eComputeShader,
            .srcAccessMask = vk::AccessFlagBits2::eShaderWrite,
            .dstStageMask = vk::PipelineStageFlagBits2::eHost | vk::PipelineStageFlagBits2::eComputeShader,
            .dstAccessMask = vk::AccessFlagBits2::eHostRead | vk::AccessFlagBits2::eShaderWrite,
        };
        cmdbuf.pipelineBarrier2(vk::DependencyInfo{.memoryBarrierCount = 1, .pMemoryBarriers = &written});
    });
    scheduler.DeferOperation([device, view, width, height, result = distances] {
        device.destroyImageView(view);
        result->Invalidate(0, result->SizeBytes());
        PhotoPage::SetDistances({reinterpret_cast<const float*>(result->mapped_data.data()), std::size_t(width) * height},
                                width);
    });
}

} // namespace Vulkan
