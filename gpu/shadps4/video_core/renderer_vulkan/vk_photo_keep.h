// SPDX-License-Identifier: GPL-2.0-or-later
// wipeout: the ship of photo mode stays solid at a long SHUTTER SPEED (photo_keep.comp).
#pragma once

#include "video_core/renderer_vulkan/vk_common.h"
#include "video_core/renderer_vulkan/vk_photo_camera.h"
#include "video_core/renderer_vulkan/vk_photo_compute.h"
#include "video_core/texture_cache/image.h"

namespace Vulkan {

class Instance;
class Scheduler;
class Runtime;

class PhotoKeep {
public:
    PhotoKeep(const Instance& instance_, Scheduler& scheduler_, Runtime& runtime_)
        : instance{instance_}, scheduler{scheduler_}, runtime{runtime_} {}

    /// Over the lit scene, in each frame of a picture. `starts`: in its first ones, where `ship` is where
    /// the ship is in the world.
    void Render(VideoCore::Image& color, VideoCore::Image& distance, VideoCore::Image& depth,
                const Photo::Camera& camera, const Photo::Vec3& ship, bool starts);
    /// Frees the image. Render makes it again.
    void Release();

private:
    void Create(u32 width, u32 height);

    const Instance& instance;
    Scheduler& scheduler;
    Runtime& runtime;
    PhotoCompute pass;
    VideoCore::UniqueImage image; ///< the ship's pixels
    vk::UniqueImageView view;
    u32 image_width = 0, image_height = 0;
    Photo::Vec3 place{}; ///< of the ship, from the camera
};

} // namespace Vulkan
