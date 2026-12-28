// SPDX-License-Identifier: GPL-2.0-or-later
// wipeout: a light placed in the game's photo mode (photo_light.comp).
// GOW3_PHOTO_LIGHT=<file> turns it on: "x y z red green blue range half [mode [size [shine [paint]]]]",
// read again every frame while photo mode is open. x y z are right, up and forward of the camera photo
// mode opened with; the light stays there while the camera moves. A changed line starts the game's
// picture again. Mode 1 shows the normals, mode 2 what the light reaches, mode 3 the
// surfaces (blue the world, red the ships, green their shine). Temporary, until the game's page
// has it.
#pragma once

#include <array>
#include <optional>
#include <string>

#include "video_core/renderer_vulkan/vk_common.h"
#include "video_core/renderer_vulkan/vk_photo_camera.h"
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

    [[nodiscard]] bool Enabled() const noexcept {
        return !file.empty();
    }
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
    /// The game's shadow casters are wanted: photo mode is open.
    [[nodiscard]] bool WantsCasters() const noexcept {
        return mode.Active();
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
        return mode.Active() && shown;
    }
    [[nodiscard]] PhotoMaterial& Materials() noexcept {
        return material;
    }
    /// A finished frame is copied to the display. Of its scene draws `surfaces` wrote their
    /// surface, `pending` could not yet.
    void OnFrame(bool paused, u32 surfaces, u32 pending);

private:
    /// One line of the file.
    struct Settings {
        Photo::Vec3 position{};
        std::array<float, 3> color{};
        float range = 0.0f;
        float half = 0.0f;
        int mode = 0;
        float size = 0.3f;  ///< the lamp's radius: soft shadows
        float shine = 0.5f; ///< of the surfaces that shine in the game, 1: polished paint
        float paint = 0.5f; ///< of the ships' hulls, most of them matt in the game
        bool operator==(const Settings&) const = default;
    };
    [[nodiscard]] std::optional<Settings> ReadSettings() const;
    void Apply();
    void CreatePipelines();
    /// Prints what the light did in this frame when it differs from the frame before.
    void Report(std::string state);

    const Instance& instance;
    Scheduler& scheduler;
    VideoCore::TextureCache& texture_cache;
    Runtime& runtime;
    std::string file;
    std::string reported;
    std::optional<Settings> shown; ///< the light in the game's current picture
    Photo::Mode mode;
    PhotoShadow shadow;
    PhotoMaterial material;
    bool surfaces_known = false; ///< all of the last frame's draws wrote theirs
    u32 unusable_casters = 0; ///< this frame's
    int finished_frames = 0;  ///< since the game's picture was complete
    VideoCore::ImageId color_id{}, depth_id{}; ///< this frame's scene
    std::optional<Photo::Camera> camera;  ///< this frame's
    std::optional<Photo::Camera> opening; ///< the first one since photo mode opened
    vk::UniqueDescriptorSetLayout desc_layout;
    vk::UniquePipelineLayout pipeline_layout;
    vk::UniquePipeline pipeline;
    vk::UniquePipeline ms_pipeline; ///< for a multisampled depth
};

} // namespace Vulkan
