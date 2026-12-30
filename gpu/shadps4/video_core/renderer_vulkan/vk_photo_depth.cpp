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

namespace Vulkan {

namespace {

constexpr s32 MaxWidth = 960, MaxHeight = 540; ///< of the result, a quarter of the scene

/// The push constants of photo_depth.comp.
struct Constants {
    std::array<s32, 2> size;
    std::array<float, 2> depth_param;
};

} // namespace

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
    const auto device = instance.GetDevice();
    if (!pass.pipeline) {
        static constexpr std::array Types{vk::DescriptorType::eSampledImage, vk::DescriptorType::eStorageBuffer};
        pass.Create(device, Types, sizeof(Constants), PHOTO_DEPTH_COMP, PHOTO_DEPTH_MS_COMP);
        distances = std::make_shared<VideoCore::Buffer>(instance, 0, u64(MaxWidth) * MaxHeight * sizeof(float),
                                                        VideoCore::MemoryType::HostCached, "photo mode: distances");
    }
    const vk::ImageView view = PhotoCompute::View(device, depth, vk::ImageAspectFlagBits::eDepth);
    scheduler.EndRendering();
    runtime.Transit(&depth, vk::ImageLayout::eShaderReadOnlyOptimal,
                    vk::PipelineStageFlagBits2::eComputeShader, vk::AccessFlagBits2::eShaderRead);
    runtime.FlushBarriers();
    // Runs on the recording thread, so it owns all it uses.
    scheduler.Record([=, buffer = distances->Handle(), layout = *pass.layout,
                      pipeline = pass.For(depth.backing->num_samples)](vk::CommandBuffer cmdbuf) {
        const vk::DescriptorImageInfo depth_info{{}, view, vk::ImageLayout::eShaderReadOnlyOptimal};
        const vk::DescriptorBufferInfo buffer_info{buffer, 0, VK_WHOLE_SIZE};
        const std::array writes{PhotoCompute::Write(0, vk::DescriptorType::eSampledImage, depth_info),
                                PhotoCompute::Write(1, vk::DescriptorType::eStorageBuffer, buffer_info)};
        cmdbuf.bindPipeline(vk::PipelineBindPoint::eCompute, pipeline);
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
