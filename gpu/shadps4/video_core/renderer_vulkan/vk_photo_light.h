// SPDX-License-Identifier: GPL-2.0-or-later
// wipeout: the lamps placed in the game's photo mode and the level of the game's own light
// (photo_light.comp). They come from the page (shim/photo_page.h). The lamps stay
// where they were placed while the camera moves. A change starts the game's picture again.
#pragma once

#include <array>
#include <chrono>
#include <future>
#include <optional>
#include <string>

#include "video_core/renderer_vulkan/vk_common.h"
#include "video_core/renderer_vulkan/vk_photo_bokeh.h"
#include "video_core/renderer_vulkan/vk_photo_camera.h"
#include "video_core/renderer_vulkan/vk_photo_compute.h"
#include "video_core/renderer_vulkan/vk_photo_lamps.h"
#include "video_core/renderer_vulkan/vk_photo_material.h"
#include "video_core/renderer_vulkan/vk_photo_shadow.h"
#include "video_core/renderer_vulkan/vk_photo_streak.h"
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

    /// Photo mode's scene in this frame, as far as it is known.
    struct Scene {
        VideoCore::ImageId color{}, depth{};
        VideoCore::ImageId distance{}; ///< from the camera, for the depth of field
        std::optional<Photo::Camera> camera;
        Photo::Blur blur; ///< the depth of field of the last frame
    };
    /// Before the pass that reads the finished scene. `takes_photo`: a photo is being taken.
    void Apply(const Scene& scene, bool takes_photo);
    /// The picture was started again, which is no move of a lamp.
    void PictureStarted() noexcept {
        settled = std::chrono::steady_clock::now();
    }
    /// The game's shadow casters are wanted: a lamp casts shadows, or may soon.
    [[nodiscard]] bool WantsCasters() const noexcept;
    void OnCaster(const PhotoShadow::Caster& caster) {
        shadow.Add(caster);
    }
    /// The scene's draws are to write their surfaces: a lamp is lit, or is likely to be soon. Their
    /// first frame takes a quarter of a second.
    [[nodiscard]] bool WantsMaterials() const noexcept;
    [[nodiscard]] PhotoMaterial& Materials() noexcept {
        return material;
    }
    [[nodiscard]] float EngineLevel(bool after_lamps) const noexcept {
        return shown.EngineLevel(after_lamps);
    }
    /// Photo mode is open: makes the passes, on a thread of their own as some drivers take half a second.
    /// `lamps`: the page is on its LIGHTING tab, so what the first lamp needs besides them too.
    void Prepare(bool lamps);
    /// After a frame. Of its scene draws `surfaces` wrote their surface, `pending` could not yet.
    /// `blends`: the picture may be held at single frames, no photo is being taken.
    void OnFrame(u32 surfaces, u32 pending, bool blends);
    /// Photo mode was closed.
    void Close();
    /// About where the game's tone curve ends, in the scene's light. EXPOSURE is 1 in the middle.
    [[nodiscard]] static float Brightest();

private:
    /// Whether a lamp or the camera moves, or did a moment ago. The lamps are points then, and
    /// the shadow maps of those that stand still are kept. Counts finished_frames.
    bool Moving(const Photo::Camera& camera, int frame, int all, bool changed, bool takes_photo);
    void CreatePipelines();
    /// While one lamp is moved, the light of the others is kept in an image.
    enum class Others : s32 { Unused, Written, Read };
    [[nodiscard]] Others OthersIn(const Photo::Camera& camera, bool moving);
    void CreateOthers(u32 width, u32 height);
    void ReleaseOthers();
    /// Prints what the light did in this frame when it differs from the frame before.
    void Report(std::string state);

    const Instance& instance;
    Scheduler& scheduler;
    VideoCore::TextureCache& texture_cache;
    VideoCore::BufferCache& buffer_cache;
    Runtime& runtime;
    std::string reported;
    Photo::Lighting shown; ///< what the game's current picture is lit with
    PhotoShadow shadow;
    PhotoMaterial material;
    PhotoStreak streak;
    PhotoBokeh bokeh;
    bool surfaces_known = false; ///< all of the last frame's draws wrote theirs
    int last_frame = 0;       ///< of the picture
    Photo::Camera last_camera{};
    std::optional<Photo::Camera> rest_camera; ///< where the shutter time starts: the lamps are placed there
    int restart_in = 0;       ///< frames until the game's picture starts once more
    int shown_back = 0;       ///< how far back the race was
    int moved_casters = 0;    ///< frames left in which the shadow maps are not kept, after that changed
    bool preview = false;     ///< what Moving() last gave
    bool winds = false;       ///< because another moment of the race was looked for
    std::chrono::steady_clock::time_point last_move{}, settled{}, preview_since{};
    std::chrono::milliseconds rest{}; ///< after the last move, until the picture starts again
    int full_frames = 0;      ///< since the game's count was full
    int finished_frames = 0;  ///< the same, without those of a move
    PhotoCompute pass;
    VideoCore::UniqueImage others_image;
    vk::UniqueImageView others_view;
    std::array<u32, 2> others_size{};
    Photo::Lighting others_shown; ///< in the last frame, as the camera
    Photo::Camera others_camera{};
    int moved_lamp = 0;   ///< the one that is moved, or was last
    int still_frames = 0; ///< since anything but that changed
    std::future<void> passes; ///< being made; the last member, so that its thread ends first
};

} // namespace Vulkan
