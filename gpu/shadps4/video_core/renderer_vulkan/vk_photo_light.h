// SPDX-License-Identifier: GPL-2.0-or-later
// wipeout: a light placed in the game's photo mode (photo_light.comp).
// GOW3_PHOTO_LIGHT=<file> turns it on: "x y z red green blue range half [mode]", read again every
// frame while photo mode is open. x y z are right, up and forward of the camera photo mode opened
// with; the light stays there while the camera moves. Temporary, until the game's page has it.
#pragma once

#include <optional>
#include <string>

#include "video_core/renderer_vulkan/vk_common.h"
#include "video_core/renderer_vulkan/vk_photo_camera.h"
#include "video_core/texture_cache/image.h"

namespace VideoCore {
class TextureCache;
}

namespace Vulkan {

class Instance;
class Scheduler;
class Runtime;

class PhotoLight {
public:
    PhotoLight(const Instance& instance, Scheduler& scheduler,
               VideoCore::TextureCache& texture_cache, Runtime& runtime);
    ~PhotoLight();

    [[nodiscard]] bool Enabled() const noexcept {
        return !file.empty();
    }
    void OnPixelShader(u64 hash) noexcept {
        mode.OnPixelShader(hash);
    }
    /// The world to clip matrix is wanted: photo mode is open and this frame's is not known yet.
    [[nodiscard]] bool WantsCamera() const noexcept {
        return mode.Active() && !camera;
    }
    void OnCamera(const float* world_to_clip) {
        camera = Photo::ReadCamera(world_to_clip);
    }
    /// The scene is finished, before the first pass that reads it.
    void Apply(VideoCore::ImageId color, VideoCore::ImageId depth);
    /// A finished frame is copied to the display.
    void OnFrame(bool paused);

private:
    void CreatePipeline();

    const Instance& instance;
    Scheduler& scheduler;
    VideoCore::TextureCache& texture_cache;
    Runtime& runtime;
    std::string file;
    Photo::Mode mode;
    std::optional<Photo::Camera> camera;  ///< this frame's
    std::optional<Photo::Camera> opening; ///< the first one since photo mode opened
    vk::UniqueDescriptorSetLayout desc_layout;
    vk::UniquePipelineLayout pipeline_layout;
    vk::UniquePipeline pipeline;
};

} // namespace Vulkan
