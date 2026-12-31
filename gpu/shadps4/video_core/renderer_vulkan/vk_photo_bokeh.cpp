// SPDX-License-Identifier: GPL-2.0-or-later
#include "video_core/renderer_vulkan/vk_photo_bokeh.h"

#include <utility>

#include "video_core/host_shaders/photo_bokeh_add_comp.h"
#include "video_core/host_shaders/photo_bokeh_spread_comp.h"
#include "video_core/host_shaders/photo_bokeh_take_comp.h"
#include "video_core/renderer_vulkan/vk_gpu_profiler.h"
#include "video_core/renderer_vulkan/vk_instance.h"
#include "video_core/renderer_vulkan/vk_runtime.h"
#include "video_core/renderer_vulkan/vk_scheduler.h"

namespace Vulkan {

namespace {

constexpr vk::Format Format = vk::Format::eR16G16B16A16Sfloat;
constexpr vk::ImageSubresourceRange Whole{vk::ImageAspectFlagBits::eColor, 0, 1, 0, 1};

/// The push constants of photo_bokeh.comp.
struct Constants {
    Photo::Blur blur;
    std::array<s32, 2> size;
    float brightest;
    float turn;
};
static_assert(sizeof(Constants) == 32);

} // namespace

void PhotoBokeh::Prepare() {
    if (steps[2].pipeline) {
        return;
    }
    using enum vk::DescriptorType;
    static constexpr std::array Types{eStorageImage, eStorageImage, eStorageImage, eStorageImage, eStorageImage};
    const auto device = instance.GetDevice();
    steps[0].Create(device, Types, sizeof(Constants), PHOTO_BOKEH_TAKE_COMP, {});
    steps[1].Create(device, Types, sizeof(Constants), PHOTO_BOKEH_SPREAD_COMP, {});
    steps[2].Create(device, Types, sizeof(Constants), PHOTO_BOKEH_ADD_COMP, {});
}

void PhotoBokeh::Create(u32 width, u32 height) {
    if (views[0] && width == image_width && height == image_height) {
        return;
    }
    Release();
    const auto device = instance.GetDevice();
    for (std::size_t i = 0; i < images.size(); ++i) {
        images[i] = VideoCore::UniqueImage(device, instance.GetAllocator());
        images[i].Create(vk::ImageCreateInfo{
            .imageType = vk::ImageType::e2D,
            .format = Format,
            .extent = i < 2 ? vk::Extent3D{width, height, 1} : vk::Extent3D{(width + 7) / 8, (height + 7) / 8, 1},
            .mipLevels = 1,
            .arrayLayers = 1,
            .samples = vk::SampleCountFlagBits::e1,
            .tiling = vk::ImageTiling::eOptimal,
            .usage = vk::ImageUsageFlagBits::eStorage,
            .initialLayout = vk::ImageLayout::eUndefined,
        });
        views[i] = Check(device.createImageViewUnique({
            .image = vk::Image(images[i]),
            .viewType = vk::ImageViewType::e2D,
            .format = Format,
            .subresourceRange = Whole,
        }));
    }
    image_width = width;
    image_height = height;
}

void PhotoBokeh::Release() {
    if (views[0]) {
        // The GPU may still use them.
        scheduler.DeferOperation([old = std::move(images), old_views = std::move(views)] {});
    }
}

void PhotoBokeh::Render(VideoCore::Image& color, VideoCore::Image& distance, vk::ImageView color_view,
                        vk::ImageView distance_view, const Photo::Blur& blur, float brightest, float turn) {
    const u32 width = color.info.size.width, height = color.info.size.height;
    const u32 half_width = (width + 1) / 2, half_height = (height + 1) / 2;
    Prepare();
    Create(half_width, half_height);
    // What the lamps and streaks wrote is read.
    for (auto* image : {&color, &distance}) {
        runtime.Transit(image, vk::ImageLayout::eGeneral, vk::PipelineStageFlagBits2::eComputeShader,
                        vk::AccessFlagBits2::eShaderRead | vk::AccessFlagBits2::eShaderWrite);
    }
    runtime.FlushBarriers();
    const Constants constants{
        .blur = blur,
        .size = {s32(width), s32(height)},
        .brightest = brightest,
        .turn = turn,
    };
    if (auto* profiler = GpuProfiler::Get()) {
        profiler->Mark(0x7068'6f74'6f04ull, [] { return "photo mode: bright lights out of focus"; });
    }
    struct Step {
        vk::PipelineLayout layout;
        vk::Pipeline pipeline;
    };
    std::array<Step, 3> all;
    for (std::size_t i = 0; i < all.size(); ++i) {
        all[i] = {*steps[i].layout, *steps[i].pipeline};
    }
    // Runs on the recording thread, so it owns all it uses.
    scheduler.Record([=, targets = std::array{vk::Image(images[0]), vk::Image(images[1]), vk::Image(images[2])},
                      halves = std::array{*views[0], *views[1]}, groups = *views[2]](vk::CommandBuffer cmdbuf) {
        const auto barrier = [&](vk::Image image, bool is_new) {
            const vk::ImageMemoryBarrier2 wait{
                .srcStageMask = vk::PipelineStageFlagBits2::eComputeShader,
                .srcAccessMask = is_new ? vk::AccessFlagBits2::eNone : vk::AccessFlagBits2::eShaderWrite,
                .dstStageMask = vk::PipelineStageFlagBits2::eComputeShader,
                .dstAccessMask = vk::AccessFlagBits2::eShaderRead | vk::AccessFlagBits2::eShaderWrite,
                .oldLayout = is_new ? vk::ImageLayout::eUndefined : vk::ImageLayout::eGeneral,
                .newLayout = vk::ImageLayout::eGeneral,
                .image = image,
                .subresourceRange = Whole,
            };
            cmdbuf.pipelineBarrier2({.imageMemoryBarrierCount = 1, .pImageMemoryBarriers = &wait});
        };
        for (const auto image : targets) {
            barrier(image, true); // the last frame's are not needed
        }
        for (u32 i = 0; i < all.size(); ++i) {
            // Into the first, from it into the second, from that into the scene.
            PhotoCompute::Run(cmdbuf, all[i].layout, all[i].pipeline,
                              {PhotoCompute::Storage(color_view), PhotoCompute::Storage(distance_view),
                               PhotoCompute::Storage(halves[i == 1 ? 0 : 1]),
                               PhotoCompute::Storage(halves[i == 1 ? 1 : 0]), PhotoCompute::Storage(groups)},
                              std::as_bytes(std::span{&constants, 1}), i < 2 ? half_width : width,
                              i < 2 ? half_height : height);
            if (i < 2) {
                barrier(targets[i], false);
            }
            if (i == 0) {
                barrier(targets[2], false);
            }
        }
    });
}

} // namespace Vulkan
