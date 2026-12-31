// SPDX-License-Identifier: GPL-2.0-or-later
#include "video_core/renderer_vulkan/vk_photo_keep.h"

#include <array>
#include <utility>

#include "video_core/host_shaders/photo_keep_comp.h"
#include "video_core/host_shaders/photo_keep_ms_comp.h"
#include "video_core/renderer_vulkan/vk_gpu_profiler.h"
#include "video_core/renderer_vulkan/vk_instance.h"
#include "video_core/renderer_vulkan/vk_runtime.h"
#include "video_core/renderer_vulkan/vk_scheduler.h"

namespace Vulkan {

namespace {

constexpr vk::Format Format = vk::Format::eR16G16B16A16Sfloat;
constexpr vk::ImageSubresourceRange Whole{vk::ImageAspectFlagBits::eColor, 0, 1, 0, 1};
constexpr float Radius = 6.0f; ///< around a ship's middle, in metres: all of it is inside

/// The push constants of photo_keep.comp.
struct Constants {
    std::array<float, 4> ship;
    std::array<float, 2> view_scale;
    std::array<float, 2> depth_param;
    std::array<s32, 2> size;
    s32 starts;
};

} // namespace

void PhotoKeep::Create(u32 width, u32 height) {
    Release();
    const auto device = instance.GetDevice();
    image = VideoCore::UniqueImage(device, instance.GetAllocator());
    image.Create(vk::ImageCreateInfo{
        .imageType = vk::ImageType::e2D,
        .format = Format,
        .extent = {width, height, 1},
        .mipLevels = 1,
        .arrayLayers = 1,
        .samples = vk::SampleCountFlagBits::e1,
        .tiling = vk::ImageTiling::eOptimal,
        .usage = vk::ImageUsageFlagBits::eStorage,
        .initialLayout = vk::ImageLayout::eUndefined,
    });
    view = Check(device.createImageViewUnique({
        .image = vk::Image(image),
        .viewType = vk::ImageViewType::e2D,
        .format = Format,
        .subresourceRange = Whole,
    }));
    image_width = width;
    image_height = height;
}

void PhotoKeep::Release() {
    if (view) {
        // The GPU may still use it.
        scheduler.DeferOperation([old = std::move(image), old_view = std::move(view)] {});
    }
}

void PhotoKeep::Render(VideoCore::Image& color, VideoCore::Image& distance, VideoCore::Image& depth,
                       const Photo::Camera& camera, const Photo::Vec3& ship, bool starts) {
    const u32 width = color.info.size.width, height = color.info.size.height;
    const auto fits = [&](const VideoCore::Image& other, vk::Format format) {
        return other.info.pixel_format == format && other.info.size.width == width &&
               other.info.size.height == height;
    };
    if (!fits(color, vk::Format::eB10G11R11UfloatPack32) || !fits(distance, vk::Format::eR16G16Sfloat) ||
        !fits(depth, vk::Format::eD32Sfloat) || !(color.usage_flags & vk::ImageUsageFlagBits::eStorage) ||
        !(distance.usage_flags & vk::ImageUsageFlagBits::eStorage)) {
        return;
    }
    const bool is_new = !view || width != image_width || height != image_height;
    if (is_new) {
        Create(width, height);
    }
    if (starts || is_new) {
        place = camera.ToView(ship);
    }
    const auto device = instance.GetDevice();
    if (!pass.pipeline) {
        using enum vk::DescriptorType;
        static constexpr std::array Types{eSampledImage, eStorageImage, eStorageImage, eStorageImage};
        pass.Create(device, Types, sizeof(Constants), PHOTO_KEEP_COMP, PHOTO_KEEP_MS_COMP);
    }
    // The scene's samples become one a pixel here, as they do when the game's next pass reads it.
    runtime.SetBackingSamples(&color, 1);
    runtime.SetBackingSamples(&distance, 1);
    const std::array views{PhotoCompute::View(device, depth, vk::ImageAspectFlagBits::eDepth),
                           PhotoCompute::View(device, color, vk::ImageAspectFlagBits::eColor),
                           PhotoCompute::View(device, distance, vk::ImageAspectFlagBits::eColor)};
    scheduler.EndRendering();
    runtime.Transit(&depth, vk::ImageLayout::eShaderReadOnlyOptimal, vk::PipelineStageFlagBits2::eComputeShader,
                    vk::AccessFlagBits2::eShaderRead);
    for (auto* target : {&color, &distance}) {
        runtime.Transit(target, vk::ImageLayout::eGeneral, vk::PipelineStageFlagBits2::eComputeShader,
                        vk::AccessFlagBits2::eShaderRead | vk::AccessFlagBits2::eShaderWrite);
    }
    runtime.FlushBarriers();
    const Constants constants{
        .ship = {place[0], place[1], place[2], Radius},
        .view_scale = {1.0f / camera.scale_x, 1.0f / camera.scale_y},
        .depth_param = {camera.depth_scale, camera.depth_offset},
        .size = {s32(width), s32(height)},
        .starts = starts || is_new,
    };
    if (auto* profiler = GpuProfiler::Get()) {
        profiler->Mark(0x7068'6f74'6f05ull, [] { return "photo mode: the ship stays solid"; });
    }
    // Runs on the recording thread, so it owns all it uses.
    scheduler.Record([=, layout = *pass.layout, pipeline = pass.For(depth.backing->num_samples), kept = *view,
                      kept_image = vk::Image(image)](vk::CommandBuffer cmdbuf) {
        const vk::ImageMemoryBarrier2 wait{
            .srcStageMask = vk::PipelineStageFlagBits2::eComputeShader,
            .srcAccessMask = is_new ? vk::AccessFlagBits2::eNone : vk::AccessFlagBits2::eShaderWrite,
            .dstStageMask = vk::PipelineStageFlagBits2::eComputeShader,
            .dstAccessMask = vk::AccessFlagBits2::eShaderRead | vk::AccessFlagBits2::eShaderWrite,
            .oldLayout = is_new ? vk::ImageLayout::eUndefined : vk::ImageLayout::eGeneral,
            .newLayout = vk::ImageLayout::eGeneral,
            .image = kept_image,
            .subresourceRange = Whole,
        };
        cmdbuf.pipelineBarrier2({.imageMemoryBarrierCount = 1, .pImageMemoryBarriers = &wait});
        PhotoCompute::Run(cmdbuf, layout, pipeline,
                          {PhotoCompute::Sampled(views[0]), PhotoCompute::Storage(views[1]),
                           PhotoCompute::Storage(views[2]), PhotoCompute::Storage(kept)},
                          std::as_bytes(std::span{&constants, 1}), width, height);
    });
    scheduler.DeferOperation([device, views] {
        for (const auto old : views) {
            device.destroyImageView(old);
        }
    });
}

} // namespace Vulkan
