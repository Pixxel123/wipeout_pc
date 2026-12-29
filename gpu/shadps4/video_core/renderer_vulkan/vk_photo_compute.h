// SPDX-License-Identifier: GPL-2.0-or-later
// wipeout: a compute pipeline of photo mode, from a shader that is not needed afterwards.
#pragma once

#include "video_core/renderer_vulkan/vk_shader_util.h"

namespace Vulkan {

[[nodiscard]] inline vk::UniquePipeline ComputePipeline(vk::Device device, vk::PipelineLayout layout,
                                                        std::span<const u32> code) {
    const vk::UniqueShaderModule module{CompileSPV(code, device), device};
    return Check(device.createComputePipelineUnique(
        {}, vk::ComputePipelineCreateInfo{
                .stage = {.stage = vk::ShaderStageFlagBits::eCompute, .module = *module, .pName = "main"},
                .layout = layout,
            }));
}

} // namespace Vulkan
