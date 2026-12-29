// SPDX-License-Identifier: GPL-2.0-or-later
// wipeout: how far away photo mode's scene is, for the page: ships and track hide the icon of a light
// behind them (photo_depth.comp).
#pragma once

#include <memory>

#include "video_core/buffer_cache/buffer.h"
#include "video_core/renderer_vulkan/vk_common.h"
#include "video_core/renderer_vulkan/vk_photo_camera.h"
#include "video_core/texture_cache/image.h"

namespace Vulkan {

class Instance;
class Scheduler;
class Runtime;

class PhotoDepth {
public:
    PhotoDepth(const Instance& instance_, Scheduler& scheduler_, Runtime& runtime_)
        : instance{instance_}, scheduler{scheduler_}, runtime{runtime_} {}

    /// Once the scene is finished. The page has it when the GPU is done, a frame or two later.
    void Read(VideoCore::Image& depth, const Photo::Camera& camera);

private:
    void CreatePipelines();

    const Instance& instance;
    Scheduler& scheduler;
    Runtime& runtime;
    std::shared_ptr<VideoCore::Buffer> distances;
    vk::UniqueDescriptorSetLayout desc_layout;
    vk::UniquePipelineLayout pipeline_layout;
    vk::UniquePipeline pipeline;
    vk::UniquePipeline ms_pipeline; ///< for a multisampled depth
};

} // namespace Vulkan
