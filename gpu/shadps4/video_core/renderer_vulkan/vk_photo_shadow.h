// SPDX-License-Identifier: GPL-2.0-or-later
// wipeout: the shadow map of a lamp in photo mode, a depth cube around it. The casters are the
// draws of the game's own sun shadow passes, which it repeats every frame before the scene.
#pragma once

#include <array>
#include <utility>
#include <vector>

#include "video_core/renderer_vulkan/vk_common.h"
#include "video_core/renderer_vulkan/vk_photo_camera.h"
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
        VAddr vertices = 0;
        u32 vertex_size = 0;
        u32 stride = 0;
        vk::Format format{};
        VAddr indices = 0;
        u32 index_count = 0;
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
    /// Draws the casters as `lamp` (world space) sees them, in the axes of `camera`. Leaves the
    /// map ready for a compute shader. Returns depth = first + second / distance along the axis.
    std::array<float, 2> Render(const Photo::Camera& camera, const Photo::Vec3& lamp, float range);

    [[nodiscard]] vk::DescriptorImageInfo Map() const noexcept {
        return {*sampler, *cube_view, vk::ImageLayout::eShaderReadOnlyOptimal};
    }

private:
    void Create();
    vk::Pipeline Pipeline(vk::Format format);

    const Instance& instance;
    Scheduler& scheduler;
    VideoCore::BufferCache& buffer_cache;
    Runtime& runtime;
    std::vector<Caster> casters; ///< this frame's
    VideoCore::UniqueImage image;
    vk::UniqueImageView cube_view;
    vk::UniqueImageView layers_view;
    vk::UniqueSampler sampler;
    vk::UniqueShaderModule shader;
    vk::UniquePipelineLayout layout;
    std::vector<std::pair<vk::Format, vk::UniquePipeline>> pipelines; ///< by position format
};

} // namespace Vulkan
