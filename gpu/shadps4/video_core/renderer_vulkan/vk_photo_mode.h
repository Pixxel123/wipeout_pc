// SPDX-License-Identifier: GPL-2.0-or-later
// wipeout: the game's photo mode as the renderer sees it: whether it is open, its scene and camera,
// and the photo being taken.
#pragma once

#include <array>
#include <optional>

#include "video_core/renderer_vulkan/vk_photo_camera.h"
#include "video_core/renderer_vulkan/vk_photo_shot.h"
#include "video_core/texture_cache/image.h"

namespace VideoCore {
class TextureCache;
}

namespace Vulkan {

class PhotoMode {
public:
    explicit PhotoMode(VideoCore::TextureCache& texture_cache_) : texture_cache{texture_cache_} {}

    /// The game is the version whose photo mode this knows.
    [[nodiscard]] bool Enabled() noexcept;
    /// Photo mode is open.
    [[nodiscard]] bool Active() const noexcept {
        return mode.Active();
    }
    /// The main scene pass draws into these.
    [[nodiscard]] bool WantsScene() const noexcept {
        return mode.Active() && !scene_depth;
    }
    void OnScene(VideoCore::ImageId depth) noexcept {
        scene_depth = depth;
    }
    [[nodiscard]] VideoCore::ImageId Depth() const noexcept {
        return scene_depth;
    }
    /// The world to clip matrix is wanted: this frame's is not known yet.
    [[nodiscard]] bool WantsCamera() const noexcept {
        return mode.Active() && !camera;
    }
    void OnCamera(const float* world_to_clip) {
        camera = Photo::ReadCamera(world_to_clip);
    }
    /// A photo is taken: the scene's draws, those with this depth, are this many of its pixels further.
    [[nodiscard]] std::array<float, 2> Shift(VideoCore::ImageId depth) const;
    /// A finished frame is copied to the display.
    void OnFrame(bool paused);

private:
    void TakePhoto();
    void ShowShot();
    void StopShot();

    VideoCore::TextureCache& texture_cache;
    bool known = false; ///< what Enabled() found
    Photo::Mode mode;
    Photo::Shot shot;
    VideoCore::ImageId scene_depth{};    ///< this frame's
    std::optional<Photo::Camera> camera; ///< the same
};

} // namespace Vulkan
