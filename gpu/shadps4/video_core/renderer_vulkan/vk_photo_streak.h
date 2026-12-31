// SPDX-License-Identifier: GPL-2.0-or-later
// wipeout: the streaks of photo mode's light paint (photo_streak.comp), over the lit scene.
#pragma once

#include "video_core/renderer_vulkan/vk_common.h"
#include "video_core/renderer_vulkan/vk_photo_camera.h"
#include "video_core/renderer_vulkan/vk_photo_compute.h"
#include "video_core/renderer_vulkan/vk_photo_lamps.h"
#include "video_core/texture_cache/image.h"

namespace VideoCore {
class BufferCache;
}

namespace Vulkan {

class Instance;
class Scheduler;
class Runtime;

class PhotoStreak {
public:
    PhotoStreak(const Instance& instance_, Scheduler& scheduler_, VideoCore::BufferCache& buffer_cache_,
                Runtime& runtime_)
        : instance{instance_}, scheduler{scheduler_}, buffer_cache{buffer_cache_}, runtime{runtime_} {}

    /// Makes what the first streak needs.
    void Prepare();
    /// After the lamps. `depth` is read as they do. `brightest`: the most the game shows.
    void Render(VideoCore::Image& color, vk::ImageView color_view, vk::ImageView depth_view, u32 depth_samples,
                const Photo::Camera& camera, const Photo::Lighting& lighting, float brightest);

private:
    const Instance& instance;
    Scheduler& scheduler;
    VideoCore::BufferCache& buffer_cache;
    Runtime& runtime;
    PhotoCompute pass;
};

} // namespace Vulkan
