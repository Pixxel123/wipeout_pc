// SPDX-License-Identifier: GPL-2.0-or-later
// wipeout: what is in focus in photo mode, shown over the scene with FOCUS GUIDE on (photo_guide.comp).
#pragma once

#include "video_core/renderer_vulkan/vk_common.h"
#include "video_core/renderer_vulkan/vk_photo_camera.h"
#include "video_core/renderer_vulkan/vk_photo_compute.h"
#include "video_core/texture_cache/image.h"

namespace Vulkan {

class Instance;
class Scheduler;
class Runtime;

class PhotoGuide {
public:
    PhotoGuide(const Instance& instance_, Scheduler& scheduler_, Runtime& runtime_)
        : instance{instance_}, scheduler{scheduler_}, runtime{runtime_} {}

    /// Once the scene is finished and lit. `distance`: from the camera, for the depth of field.
    void Render(VideoCore::Image& color, VideoCore::Image& distance, const Photo::Blur& blur, float brightest);

private:
    const Instance& instance;
    Scheduler& scheduler;
    Runtime& runtime;
    PhotoCompute pass;
};

} // namespace Vulkan
