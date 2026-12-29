// SPDX-License-Identifier: GPL-2.0-or-later
// wipeout: the target that the scene's shader variants for photo mode write their surface to
// (photo_material_pass.cpp has the contents). Cleared once a frame, read by photo_light.comp.
#pragma once

#include "video_core/renderer_vulkan/vk_common.h"
#include "video_core/texture_cache/image.h"

namespace Vulkan {

class Instance;
class Scheduler;
struct RenderState;

class PhotoMaterial {
public:
    static constexpr vk::Format Format = vk::Format::eA2B10G10R10UnormPack32;

    PhotoMaterial(const Instance& instance, Scheduler& scheduler);
    ~PhotoMaterial();

    /// Adds the target to a scene pass, with as many samples as its depth.
    void Attach(RenderState& state, u32 samples);
    /// The surfaces of this frame for a compute shader, in the layout
    /// eShaderReadOnlyOptimal. Outside a pass.
    [[nodiscard]] vk::ImageView PrepareRead(u32 width, u32 height, u32 samples);
    /// Frees the target. Attach and PrepareRead make it again.
    void Release();
    void OnFrame() noexcept {
        written = false;
    }

private:
    void Create(u32 width, u32 height, u32 samples);
    void To(vk::ImageLayout layout, vk::PipelineStageFlags2 stage, vk::AccessFlags2 access);

    const Instance& instance;
    Scheduler& scheduler;
    VideoCore::UniqueImage image;
    vk::UniqueImageView view;
    vk::ImageLayout current = vk::ImageLayout::eUndefined;
    u32 image_width = 0, image_height = 0, image_samples = 0;
    bool written = false; ///< in this frame
};

} // namespace Vulkan
