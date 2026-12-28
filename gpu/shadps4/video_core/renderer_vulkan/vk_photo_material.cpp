// SPDX-License-Identifier: GPL-2.0-or-later
#include "video_core/renderer_vulkan/vk_photo_material.h"

#include <algorithm>
#include <cstdio>
#include <utility>

#include "shader_recompiler/runtime_info.h"
#include "video_core/renderer_vulkan/vk_instance.h"
#include "video_core/renderer_vulkan/vk_scheduler.h"

namespace Vulkan {

static constexpr vk::ImageSubresourceRange Whole{vk::ImageAspectFlagBits::eColor, 0, 1, 0, 1};

PhotoMaterial::PhotoMaterial(const Instance& instance_, Scheduler& scheduler_)
    : instance{instance_}, scheduler{scheduler_} {}

PhotoMaterial::~PhotoMaterial() = default;

void PhotoMaterial::Create(u32 width, u32 height, u32 samples) {
    if (view && width == image_width && height == image_height && samples == image_samples) {
        return;
    }
    if (view) {
        scheduler.Finish();
        view.reset();
    }
    // More than one line a visit: passes of different sizes take turns, and the lamps lose surfaces.
    std::printf("Photo light: surfaces in %ux%u with %u samples\n", width, height, samples);
    const auto device = instance.GetDevice();
    image = VideoCore::UniqueImage(device, instance.GetAllocator());
    image.Create(vk::ImageCreateInfo{
        .imageType = vk::ImageType::e2D,
        .format = Format,
        .extent = {width, height, 1},
        .mipLevels = 1,
        .arrayLayers = 1,
        .samples = vk::SampleCountFlagBits(samples),
        .tiling = vk::ImageTiling::eOptimal,
        .usage = vk::ImageUsageFlagBits::eColorAttachment | vk::ImageUsageFlagBits::eSampled |
                 vk::ImageUsageFlagBits::eTransferDst,
        .initialLayout = vk::ImageLayout::eUndefined,
    });
    view = Check(device.createImageViewUnique({
        .image = vk::Image(image),
        .viewType = vk::ImageViewType::e2D,
        .format = Format,
        .subresourceRange = Whole,
    }));
    current = vk::ImageLayout::eUndefined;
    image_width = width;
    image_height = height;
    image_samples = samples;
    written = false;
}

vk::ImageMemoryBarrier2 PhotoMaterial::To(vk::ImageLayout layout, vk::PipelineStageFlags2 stage,
                                          vk::AccessFlags2 access) {
    return {
        .srcStageMask = vk::PipelineStageFlagBits2::eAllCommands,
        .srcAccessMask = vk::AccessFlagBits2::eMemoryRead | vk::AccessFlagBits2::eMemoryWrite,
        .dstStageMask = stage,
        .dstAccessMask = access,
        .oldLayout = std::exchange(current, layout),
        .newLayout = layout,
        .image = vk::Image(image),
        .subresourceRange = Whole,
    };
}

void PhotoMaterial::Attach(RenderState& state, u32 samples) {
    constexpr u32 slot = Shader::PhotoMaterial::Output;
    Create(state.width, state.height, samples);
    auto& attachment = state.color_attachments[slot];
    attachment = {};
    attachment.image_view = *view;
    attachment.image_layout = vk::ImageLayout::eColorAttachmentOptimal;
    if (!written || current != vk::ImageLayout::eColorAttachmentOptimal) {
        scheduler.EndRendering();
        if (!written) {
            current = vk::ImageLayout::eUndefined; // the last frame's are not needed
        }
        const auto barrier = To(vk::ImageLayout::eColorAttachmentOptimal,
                                vk::PipelineStageFlagBits2::eColorAttachmentOutput,
                                vk::AccessFlagBits2::eColorAttachmentWrite |
                                    vk::AccessFlagBits2::eColorAttachmentRead);
        scheduler.Record([barrier](vk::CommandBuffer cmd) {
            cmd.pipelineBarrier2({.imageMemoryBarrierCount = 1, .pImageMemoryBarriers = &barrier});
        });
        attachment.is_clear = !written;
        written = true;
    }
    state.num_color_attachments = std::max<u16>(state.num_color_attachments, slot + 1);
}

vk::ImageView PhotoMaterial::PrepareRead(u32 width, u32 height, u32 samples) {
    Create(width, height, samples);
    const auto record = [this](const vk::ImageMemoryBarrier2& barrier) {
        scheduler.Record([barrier](vk::CommandBuffer cmd) {
            cmd.pipelineBarrier2({.imageMemoryBarrierCount = 1, .pImageMemoryBarriers = &barrier});
        });
    };
    if (!written) {
        // No scene shader has its variant yet: nothing is known.
        record(To(vk::ImageLayout::eTransferDstOptimal, vk::PipelineStageFlagBits2::eClear,
                  vk::AccessFlagBits2::eTransferWrite));
        scheduler.Record([target = vk::Image(image), layout = current](vk::CommandBuffer cmd) {
            cmd.clearColorImage(target, layout, vk::ClearColorValue{}, Whole);
        });
    }
    // Not eGeneral: AMD's driver would unpack the compressed samples, 66 MB a frame.
    record(To(vk::ImageLayout::eShaderReadOnlyOptimal, vk::PipelineStageFlagBits2::eComputeShader,
              vk::AccessFlagBits2::eShaderRead));
    return *view;
}

} // namespace Vulkan
