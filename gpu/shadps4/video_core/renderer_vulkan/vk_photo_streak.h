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
    struct Views {
        vk::ImageView color, depth, material, distance;
        u32 samples; ///< of depth and material
    };
    /// After the lamps. The views are as they left them. Without `distance` its view is empty, too.
    /// `brightest`: the most the game shows. `sharp`: a distance that the depth of field leaves sharp,
    /// 0 without it.
    void Render(VideoCore::Image& color, VideoCore::Image* distance, const Views& views,
                const Photo::Camera& camera, const Photo::Camera& rest, const Photo::Lighting& lighting,
                float brightest, float sharp);

private:
    const Instance& instance;
    Scheduler& scheduler;
    VideoCore::BufferCache& buffer_cache;
    Runtime& runtime;
    PhotoCompute pass;
};

} // namespace Vulkan
