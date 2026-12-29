// SPDX-License-Identifier: GPL-2.0-or-later
// wipeout: the shadow maps of the lamps in photo mode, a depth cube around each. The casters are the
// draws of the game's own sun shadow passes, which it repeats every frame before the scene.
#pragma once

#include <algorithm>
#include <array>
#include <optional>
#include <span>
#include <utility>
#include <vector>

#include "video_core/renderer_vulkan/vk_common.h"
#include "video_core/renderer_vulkan/vk_photo_camera.h"
#include "video_core/renderer_vulkan/vk_photo_lamps.h"
#include "video_core/texture_cache/image.h"

namespace VideoCore {
class BufferCache;
}

namespace Vulkan {

class Instance;
class Scheduler;
class Runtime;

class PhotoShadow {
public:
    /// An indexed draw of the game: a position first in each vertex, and where the object is.
    struct Caster {
        VAddr indices = 0; ///< these two first: they tell most casters apart in Add
        u32 index_count = 0;
        VAddr vertices = 0;
        u32 vertex_size = 0;
        u32 stride = 0;
        vk::Format format{};
        vk::IndexType index_type{};
        s32 first_vertex = 0;
        vk::PrimitiveTopology topology{};
        Photo::Model model = Photo::Unmoved;
        bool operator==(const Caster&) const = default;
    };

    PhotoShadow(const Instance& instance, Scheduler& scheduler,
                VideoCore::BufferCache& buffer_cache, Runtime& runtime);
    ~PhotoShadow();

    /// The sun's maps overlap, so an object can come more than once.
    void Add(const Caster& caster);
    void Clear() noexcept {
        casters.clear();
    }
    [[nodiscard]] std::size_t Count() const noexcept {
        return casters.size();
    }
    /// Makes what Render needs for the casters of this frame, so that the first lamp need not wait.
    void Prepare();
    static constexpr float Near = 0.05f; ///< also in photo_shadow.vert

    /// A lamp whose map is wanted.
    struct Source {
        Photo::Vec3 position{}; ///< world space
        float range = 0.0f;
        /// The frame of the photo: its shutter moves the casters. While a picture keeps starting
        /// again (0), the map of a lamp that stands still is kept.
        int frame = 0;
        bool operator==(const Source&) const = default;
    };
    /// Draws the casters as the lamps see them, in the world's axes: lamp i into cube i, those
    /// without a value not at all. Leaves the maps ready for a compute shader.
    void Render(std::span<const std::optional<Source>> sources);

    /// depth = first + second / distance along the axis.
    [[nodiscard]] static std::array<float, 2> DepthParam(float range) noexcept {
        const float far = Far(range);
        return {far / (far - Near), -far * Near / (far - Near)};
    }
    [[nodiscard]] vk::DescriptorImageInfo Maps() const noexcept {
        return {*sampler, *cubes_view, vk::ImageLayout::eShaderReadOnlyOptimal};
    }
    /// Draws every map again, whatever it shows.
    void Forget() noexcept {
        drawn = {};
    }
    /// Maps drawn since the last call, for the log.
    [[nodiscard]] u32 TakeDrawn() noexcept {
        return std::exchange(maps_drawn, 0);
    }

private:
    [[nodiscard]] static float Far(float range) noexcept {
        return std::max(range, Near * 2.0f);
    }
    void Create();
    vk::UniqueImageView View(vk::ImageViewType type, u32 layer, u32 layers);
    /// The maps of neighbouring lamps, to draw into.
    vk::ImageView Target(u32 first, u32 count);
    vk::Pipeline Pipeline(vk::Format format);

    const Instance& instance;
    Scheduler& scheduler;
    VideoCore::BufferCache& buffer_cache;
    Runtime& runtime;
    std::vector<Caster> casters; ///< this frame's
    VideoCore::UniqueImage image;
    vk::UniqueImageView cubes_view;
    std::array<vk::UniqueImageView, Photo::MaxLamps * Photo::MaxLamps> targets; ///< by Target
    vk::UniqueSampler sampler;
    vk::UniqueShaderModule shader;
    vk::UniquePipelineLayout layout;
    std::array<std::optional<Source>, Photo::MaxLamps> drawn{}; ///< what each map shows
    u32 maps_drawn = 0;
    std::vector<std::pair<vk::Format, vk::UniquePipeline>> pipelines; ///< by position format
};

} // namespace Vulkan
