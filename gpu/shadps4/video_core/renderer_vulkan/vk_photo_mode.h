// SPDX-License-Identifier: GPL-2.0-or-later
// wipeout: the game's photo mode as the renderer sees it: whether it is open, and the camera of its
// scene.
#pragma once

#include <optional>

#include "video_core/renderer_vulkan/vk_photo_camera.h"
#include "video_core/texture_cache/image.h"

namespace Vulkan {

class PhotoMode {
public:
    /// The game is the version whose photo mode this knows.
    [[nodiscard]] bool Enabled() noexcept;
    /// Photo mode is open.
    [[nodiscard]] bool Active() const noexcept {
        return mode.Active();
    }
    /// The depth of the main scene pass is wanted.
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
    /// A finished frame is copied to the display.
    void OnFrame(bool paused);

private:
    bool known = false; ///< what Enabled() found
    Photo::Mode mode;
    VideoCore::ImageId scene_depth{};    ///< this frame's
    std::optional<Photo::Camera> camera; ///< the same
};

} // namespace Vulkan
