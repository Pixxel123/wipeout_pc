// SPDX-License-Identifier: GPL-2.0-or-later
// wipeout: bright lights out of focus in photo mode (photo_bokeh.comp), over the lit scene.
#pragma once

#include <array>

#include "video_core/renderer_vulkan/vk_common.h"
#include "video_core/renderer_vulkan/vk_photo_camera.h"
#include "video_core/renderer_vulkan/vk_photo_compute.h"
#include "video_core/texture_cache/image.h"

namespace Vulkan {

class Instance;
class Scheduler;
class Runtime;

class PhotoBokeh {
public:
    PhotoBokeh(const Instance& instance_, Scheduler& scheduler_, Runtime& runtime_)
        : instance{instance_}, scheduler{scheduler_}, runtime{runtime_} {}

    /// Makes the pipelines.
    void Prepare();
    /// After the lamps and streaks. The views are those of the two images. `turn`: 0 to 1, for each
    /// frame of a picture.
    void Render(VideoCore::Image& color, VideoCore::Image& distance, vk::ImageView color_view,
                vk::ImageView distance_view, const Photo::Blur& blur, float brightest, float turn);
    /// Frees the images. Render makes them again.
    void Release();

private:
    void Create(u32 width, u32 height);

    const Instance& instance;
    Scheduler& scheduler;
    Runtime& runtime;
    std::array<PhotoCompute, 3> steps;
    std::array<VideoCore::UniqueImage, 3> images; ///< two of half the scene's size, one with a pixel for 8x8 of theirs
    std::array<vk::UniqueImageView, 3> views;
    u32 image_width = 0, image_height = 0;
};

} // namespace Vulkan
