// SPDX-License-Identifier: GPL-2.0-or-later
// wipeout: the lamps placed in the game's photo mode and the level of the game's own light
// (photo_light.comp). They come from the lighting page (shim/photo_page.h). The lamps stay
// where they were placed while the camera moves. A change starts the game's picture again.
#pragma once

#include <array>
#include <chrono>
#include <optional>
#include <string>

#include "video_core/renderer_vulkan/vk_common.h"
#include "video_core/renderer_vulkan/vk_photo_camera.h"
#include "video_core/renderer_vulkan/vk_photo_lamps.h"
#include "video_core/renderer_vulkan/vk_photo_material.h"
#include "video_core/renderer_vulkan/vk_photo_shadow.h"
#include "video_core/renderer_vulkan/vk_photo_shot.h"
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
               VideoCore::TextureCache& texture_cache, VideoCore::BufferCache& buffer_cache,
               Runtime& runtime);
    ~PhotoLight();

    /// The game is the version whose photo mode this knows.
    [[nodiscard]] bool Enabled() noexcept;
    /// The main scene pass draws into these.
    [[nodiscard]] bool WantsScene() const noexcept {
        return mode.Active() && !color_id;
    }
    void OnScene(VideoCore::ImageId color, VideoCore::ImageId depth) noexcept {
        color_id = color;
        depth_id = depth;
    }
    [[nodiscard]] VideoCore::ImageId Depth() const noexcept {
        return depth_id;
    }
    /// Before each draw with a single colour target: lights the scene once it is finished.
    /// `reduced`: the scene's pixels are in the upscaler's smaller images, which stay unlit.
    void OnPixelShader(u64 hash, bool reduced) {
        if (hash != Photo::SceneReader || !mode.Shown()) {
            return;
        }
        if (reduced) {
            Report("off, the scene is drawn at a reduced size");
            return;
        }
        Apply();
    }
    /// The world to clip matrix is wanted: photo mode is open and this frame's is not known yet.
    [[nodiscard]] bool WantsCamera() const noexcept {
        return mode.Active() && !camera;
    }
    /// `z_scale` and `z_offset`: the viewport's, from the depth in clip space to the stored one.
    void OnCamera(const float* world_to_clip, float z_scale, float z_offset) {
        camera = Photo::ReadCamera(world_to_clip);
        if (camera) {
            camera->ApplyViewport(z_scale, z_offset);
        }
    }
    /// The game's shadow casters are wanted: a lamp in photo mode casts shadows, or may soon.
    [[nodiscard]] bool WantsCasters() const noexcept;
    void OnCaster(const PhotoShadow::Caster& caster) {
        shadow.Add(caster);
    }
    /// The scene's draws are to write their surfaces: a lamp is lit in photo mode, or is likely to
    /// be soon. Their first frame takes a quarter of a second.
    [[nodiscard]] bool WantsMaterials() const noexcept;
    [[nodiscard]] PhotoMaterial& Materials() noexcept {
        return material;
    }
    /// A photo is taken: the scene's draws, those with this depth, are this many of its pixels further.
    [[nodiscard]] std::array<float, 2> Shift(VideoCore::ImageId depth) const;
    /// A finished frame is copied to the display. Of its scene draws `surfaces` wrote their
    /// surface, `pending` could not yet.
    void OnFrame(bool paused, u32 surfaces, u32 pending);

private:
    void Apply();
    void TakePhoto();
    void ShowShot();
    void StopShot();
    /// Whether a lamp or the camera moves, or did a moment ago. The lamps are points then, and
    /// the shadow maps of those that stand still are kept. Counts finished_frames.
    bool Moving(int frame, int all, bool changed);
    void CreatePipelines();
    /// Prints what the light did in this frame when it differs from the frame before.
    void Report(std::string state);

    const Instance& instance;
    Scheduler& scheduler;
    VideoCore::TextureCache& texture_cache;
    VideoCore::BufferCache& buffer_cache;
    Runtime& runtime;
    bool known = false; ///< what Enabled() found
    std::string reported;
    Photo::Lighting shown; ///< what the game's current picture is lit with
    Photo::Mode mode;
    Photo::Shot shot;
    PhotoShadow shadow;
    PhotoMaterial material;
    bool surfaces_known = false; ///< all of the last frame's draws wrote theirs
    int last_frame = 0;       ///< of the picture
    Photo::Camera last_camera{};
    int shown_back = 0;       ///< how far back the race was
    bool preview = false;     ///< what Moving() last gave
    bool winds = false;       ///< because another moment of the race was looked for
    std::chrono::steady_clock::time_point last_move{}, settled{}, preview_since{};
    std::chrono::milliseconds rest{}; ///< after the last move, until the picture starts again
    int full_frames = 0;      ///< since the game's count was full
    int finished_frames = 0;  ///< the same, without those of a move
    VideoCore::ImageId color_id{}, depth_id{}; ///< this frame's scene
    std::optional<Photo::Camera> camera;  ///< this frame's
    vk::UniqueDescriptorSetLayout desc_layout;
    vk::UniquePipelineLayout pipeline_layout;
    vk::UniquePipeline pipeline;
    vk::UniquePipeline ms_pipeline; ///< for a multisampled depth
};

} // namespace Vulkan
