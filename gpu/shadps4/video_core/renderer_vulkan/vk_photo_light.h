// SPDX-License-Identifier: GPL-2.0-or-later
// wipeout: the lamps placed in the game's photo mode and the level of the game's own light
// (photo_light.comp). They come from the lighting page (shim/photo_page.h). For scripted tests
// GOW3_PHOTO_LIGHT=<file> takes its place: its lines (vk_photo_lamps.h) are read again every frame
// while photo mode is open. The lamps stay where they were placed while the camera moves. A change
// starts the game's picture again.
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
        mode.OnPixelShader(hash);
        if (hash != Photo::SceneReader || !mode.Active()) {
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
    /// The game's shadow casters are wanted: a lamp in photo mode casts shadows.
    [[nodiscard]] bool WantsCasters() const noexcept {
        return mode.Active() && shown.CastsShadows();
    }
    void OnCaster(const PhotoShadow::Caster& caster) {
        shadow.Add(caster);
    }
    /// One this can't draw, for the log.
    void OnUnusableCaster() noexcept {
        ++unusable_casters;
    }
    /// The scene's draws are to write their surfaces: a lamp is lit in photo mode.
    [[nodiscard]] bool WantsMaterials() const noexcept {
        return mode.Active() && shown.count > 0;
    }
    [[nodiscard]] PhotoMaterial& Materials() noexcept {
        return material;
    }
    /// A finished frame is copied to the display. Of its scene draws `surfaces` wrote their
    /// surface, `pending` could not yet.
    void OnFrame(bool paused, u32 surfaces, u32 pending);

private:
    [[nodiscard]] Photo::Lighting ReadLighting() const;
    void Apply();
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
    std::string file;
    std::string reported;
    Photo::Lighting shown; ///< what the game's current picture is lit with
    Photo::Mode mode;
    PhotoShadow shadow;
    PhotoMaterial material;
    bool surfaces_known = false; ///< all of the last frame's draws wrote theirs
    u32 unusable_casters = 0; ///< this frame's
    int lit_frames = 0;       ///< for the log, with the shadow maps drawn in them
    int last_frame = 0;       ///< of the picture
    Photo::Camera last_camera{};
    bool preview = false;     ///< what Moving() last gave
    std::chrono::steady_clock::time_point last_move{}, settled{};
    int finished_frames = 0;  ///< since the game's picture was complete
    VideoCore::ImageId color_id{}, depth_id{}; ///< this frame's scene
    std::optional<Photo::Camera> camera;  ///< this frame's
    /// Where the lamps were placed from; the first is the camera photo mode opened with.
    std::array<std::optional<Photo::Camera>, Photo::MaxLamps> places;
    vk::UniqueDescriptorSetLayout desc_layout;
    vk::UniquePipelineLayout pipeline_layout;
    vk::UniquePipeline pipeline;
    vk::UniquePipeline ms_pipeline; ///< for a multisampled depth
};

} // namespace Vulkan
