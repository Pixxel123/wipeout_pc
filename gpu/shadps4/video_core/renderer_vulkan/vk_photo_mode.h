// SPDX-License-Identifier: GPL-2.0-or-later
// wipeout: the game's photo mode as the renderer sees it: whether it is open, its scene and camera,
// the photo being taken, and the lights.
#pragma once

#include <array>
#include <optional>

#include "video_core/renderer_vulkan/vk_photo_camera.h"
#include "video_core/renderer_vulkan/vk_photo_depth.h"
#include "video_core/renderer_vulkan/vk_photo_guide.h"
#include "video_core/renderer_vulkan/vk_photo_keep.h"
#include "video_core/renderer_vulkan/vk_photo_light.h"
#include "video_core/renderer_vulkan/vk_photo_shot.h"

namespace Vulkan {

class PhotoMode {
public:
    PhotoMode(const Instance& instance, Scheduler& scheduler,
              VideoCore::TextureCache& texture_cache, VideoCore::BufferCache& buffer_cache,
              Runtime& runtime);

    /// Photo mode is open.
    [[nodiscard]] bool Active() const noexcept {
        return mode.Active();
    }
    /// The main scene pass draws into these.
    [[nodiscard]] bool WantsScene() const noexcept {
        return mode.Active() && !scene.color;
    }
    void OnScene(VideoCore::ImageId color, VideoCore::ImageId distance, VideoCore::ImageId depth) noexcept {
        scene.color = color;
        scene.distance = distance;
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
        } else {
            OnScene({}, {}, {}); // a reflection's pass, which comes before the scene's
        }
    }
    /// The depth of field's constants: used from the next frame on.
    [[nodiscard]] bool WantsBlur() const noexcept {
        return mode.Shown();
    }
    void OnBlur(const float (&values)[4]) noexcept {
        next_blur = {values[0], values[1], values[2], values[3]};
    }
    [[nodiscard]] bool WantsCasters() const noexcept {
        return mode.Active() && light.WantsCasters();
    }
    [[nodiscard]] bool WantsMaterials() const noexcept {
        return mode.Active() && light.WantsMaterials();
    }
    /// How much brighter than its own the game's draws of the engines' light are to be while it is open.
    [[nodiscard]] float EngineLevel(bool after_lamps) const noexcept {
        return light.EngineLevel(after_lamps);
    }
    [[nodiscard]] PhotoLight& Light() noexcept {
        return light;
    }
    /// A photo is taken: the scene's draws, those with this depth, are this many of its pixels further.
    [[nodiscard]] std::array<float, 2> Shift(VideoCore::ImageId depth) const;
    /// A finished frame is copied to the display. Of its scene draws `surfaces` wrote their
    /// surface, `pending` could not yet.
    void OnFrame(u32 surfaces, u32 pending);

private:
    void OnFinishedScene();
    void KeepShip();
    void TakePhoto();
    void ShowShot();
    void StopShot();

    VideoCore::TextureCache& texture_cache;
    Photo::Mode mode;
    Photo::Shot shot;
    PhotoLight::Scene scene; ///< this frame's
    Photo::Blur next_blur;   ///< none when the game does not blur
    PhotoLight light;
    PhotoDepth depth;
    PhotoGuide guide;
    PhotoKeep keep;
    Photo::Keeping keeping;
    bool guided = false; ///< the game's current picture has it
};

} // namespace Vulkan
