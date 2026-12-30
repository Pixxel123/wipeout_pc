// SPDX-License-Identifier: GPL-2.0-or-later
// wipeout: the game's photo mode as the renderer sees it: whether it is open, its scene and camera,
// the photo being taken, and the lights.
#pragma once

#include <array>
#include <optional>

#include "video_core/renderer_vulkan/vk_photo_camera.h"
#include "video_core/renderer_vulkan/vk_photo_depth.h"
#include "video_core/renderer_vulkan/vk_photo_light.h"
#include "video_core/renderer_vulkan/vk_photo_shot.h"

namespace Vulkan {

class PhotoMode {
public:
    PhotoMode(const Instance& instance, Scheduler& scheduler,
              VideoCore::TextureCache& texture_cache, VideoCore::BufferCache& buffer_cache,
              Runtime& runtime);

    /// The game is the version whose photo mode this knows.
    [[nodiscard]] bool Enabled() noexcept;
    /// Photo mode is open.
    [[nodiscard]] bool Active() const noexcept {
        return mode.Active();
    }
    /// The main scene pass draws into these.
    [[nodiscard]] bool WantsScene() const noexcept {
        return mode.Active() && !scene.color;
    }
    void OnScene(VideoCore::ImageId color, VideoCore::ImageId depth) noexcept {
        scene.color = color;
        scene.depth = depth;
    }
    [[nodiscard]] VideoCore::ImageId Depth() const noexcept {
        return scene.depth;
    }
    /// Before each draw with a single colour target: lights the scene once it is finished.
    void OnPixelShader(u64 hash) {
        if (hash == Photo::SceneReader && mode.Shown()) {
            OnFinishedScene();
        }
    }
    /// The world to clip matrix is wanted: this frame's is not known yet.
    [[nodiscard]] bool WantsCamera() const noexcept {
        return mode.Active() && !scene.camera;
    }
    /// `z_scale` and `z_offset`: the viewport's, from the depth in clip space to the stored one.
    void OnCamera(const float* world_to_clip, float z_scale, float z_offset) {
        scene.camera = Photo::ReadCamera(world_to_clip);
        if (scene.camera) {
            scene.camera->ApplyViewport(z_scale, z_offset);
        }
    }
    [[nodiscard]] bool WantsCasters() const noexcept {
        return mode.Active() && light.WantsCasters();
    }
    [[nodiscard]] bool WantsMaterials() const noexcept {
        return mode.Active() && light.WantsMaterials();
    }
    [[nodiscard]] PhotoLight& Light() noexcept {
        return light;
    }
    /// A photo is taken: the scene's draws, those with this depth, are this many of its pixels further.
    [[nodiscard]] std::array<float, 2> Shift(VideoCore::ImageId depth) const;
    /// A finished frame is copied to the display. Of its scene draws `surfaces` wrote their
    /// surface, `pending` could not yet.
    void OnFrame(bool paused, u32 surfaces, u32 pending);

private:
    void OnFinishedScene();
    void TakePhoto();
    void ShowShot();
    void StopShot();

    VideoCore::TextureCache& texture_cache;
    bool known = false; ///< what Enabled() found
    Photo::Mode mode;
    Photo::Shot shot;
    PhotoLight::Scene scene; ///< this frame's
    PhotoLight light;
    PhotoDepth depth;
};

} // namespace Vulkan
