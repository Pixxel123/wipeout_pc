// SPDX-License-Identifier: GPL-2.0-or-later
#include "video_core/renderer_vulkan/vk_photo_guide.h"

#include <array>

#include "video_core/host_shaders/photo_guide_comp.h"
#include "video_core/renderer_vulkan/vk_instance.h"
#include "video_core/renderer_vulkan/vk_runtime.h"
#include "video_core/renderer_vulkan/vk_scheduler.h"

namespace Vulkan {

namespace {

/// The push constants of photo_guide.comp.
struct Constants {
    Photo::Blur blur;
    std::array<s32, 2> size;
    float brightest;
};

} // namespace

void PhotoGuide::Render(VideoCore::Image& color, VideoCore::Image& distance, const Photo::Blur& blur,
                        float brightest) {
    const u32 width = color.info.size.width, height = color.info.size.height;
    if (color.info.pixel_format != vk::Format::eB10G11R11UfloatPack32 ||
        distance.info.pixel_format != vk::Format::eR16G16Sfloat || distance.info.size.width != width ||
        distance.info.size.height != height || !(color.usage_flags & vk::ImageUsageFlagBits::eStorage) ||
        !(distance.usage_flags & vk::ImageUsageFlagBits::eStorage)) {
        return;
    }
    const auto device = instance.GetDevice();
    if (!pass.pipeline) {
        static constexpr std::array Types{vk::DescriptorType::eStorageImage, vk::DescriptorType::eStorageImage};
        pass.Create(device, Types, sizeof(Constants), PHOTO_GUIDE_COMP, {});
    }
    // The scene's samples become one a pixel here, as they do when the game's next pass reads it.
    runtime.SetBackingSamples(&color, 1);
    runtime.SetBackingSamples(&distance, 1);
    const std::array views{PhotoCompute::View(device, color, vk::ImageAspectFlagBits::eColor),
                           PhotoCompute::View(device, distance, vk::ImageAspectFlagBits::eColor)};
    scheduler.EndRendering();
    for (auto* image : {&color, &distance}) {
        runtime.Transit(image, vk::ImageLayout::eGeneral, vk::PipelineStageFlagBits2::eComputeShader,
                        vk::AccessFlagBits2::eShaderRead | vk::AccessFlagBits2::eShaderWrite);
    }
    runtime.FlushBarriers();
    const Constants constants{.blur = blur, .size = {s32(width), s32(height)}, .brightest = brightest};
    // Runs on the recording thread, so it owns all it uses.
    scheduler.Record([=, layout = *pass.layout, pipeline = *pass.pipeline](vk::CommandBuffer cmdbuf) {
        PhotoCompute::Run(cmdbuf, layout, pipeline, {PhotoCompute::Storage(views[0]), PhotoCompute::Storage(views[1])},
                          std::as_bytes(std::span{&constants, 1}), width, height);
    });
    scheduler.DeferOperation([device, views] {
        for (const auto view : views) {
            device.destroyImageView(view);
        }
    });
}

} // namespace Vulkan
