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
    /// Draws the casters as the lamps see them, in the world's axes: lamp i into cube i, or the only one
    /// that changed into the map apart. Leaves the maps ready for a compute shader.
    void Render(std::span<const Source> sources);

    /// depth = first + second / distance along the axis.
    [[nodiscard]] static std::array<float, 2> DepthParam(float range) noexcept {
        const float end = Far(range);
        return {end / (end - Near), -end * Near / (end - Near)};
    }
    [[nodiscard]] vk::DescriptorImageInfo Maps() const noexcept {
        return {*sampler, *maps.cubes, vk::ImageLayout::eShaderReadOnlyOptimal};
    }
    /// Of the lamp Apart().
    [[nodiscard]] vk::DescriptorImageInfo MapApart() const noexcept {
        return {*sampler, *apart.cubes, vk::ImageLayout::eShaderReadOnlyOptimal};
    }
    /// The lamp whose map is not among the others: -1 for none.
    [[nodiscard]] int Apart() const noexcept {
        return lamp_apart;
    }
    /// The casters are elsewhere than in the last frame: draws every map again.
    void Forget() noexcept {
        drawn = {};
        drawn_apart.reset();
    }
    /// Frees the maps. Render and Prepare make them again.
    void Release();

private:
    [[nodiscard]] static float Far(float range) noexcept {
        return std::max(range, Near * 2.0f);
    }
    /// Always cleared as a whole: a part of an image costs the Steam Deck more than twice as much a cube.
    struct Cubes {
        u32 layer_count = 0;
        VideoCore::UniqueImage image;
        vk::UniqueImageView cubes, layers; ///< to read and to draw into
    };
    Cubes Create(u32 count);
    void CreateMaps();
    vk::Pipeline Pipeline(vk::Format format);

    const Instance& instance;
    Scheduler& scheduler;
    VideoCore::BufferCache& buffer_cache;
    Runtime& runtime;
    std::vector<Caster> casters; ///< this frame's
    Cubes maps;  ///< for all lamps from the start, 24 MB each: making more of them later is a hitch
    Cubes apart; ///< one, for a lamp that moves while the others stand still
    int lamp_apart = -1;
    std::optional<Source> drawn_apart;
    vk::UniqueSampler sampler;
    vk::UniqueShaderModule shader;
    vk::UniquePipelineLayout layout;
    std::array<std::optional<Source>, Photo::MaxLamps> drawn{}; ///< what each of `maps` shows
    std::vector<std::pair<vk::Format, vk::UniquePipeline>> pipelines; ///< by position format
};

} // namespace Vulkan
