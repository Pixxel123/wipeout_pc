// SPDX-License-Identifier: GPL-2.0-or-later
// wipeout: a compute pass of photo mode over its scene, whose depth can be multisampled.
#pragma once

#include <span>
#include <vector>

#include "video_core/renderer_vulkan/vk_platform.h"
#include "video_core/renderer_vulkan/vk_shader_util.h"
#include "video_core/texture_cache/image.h"

namespace Vulkan {

struct PhotoCompute {
    vk::UniqueDescriptorSetLayout descriptors;
    vk::UniquePipelineLayout layout;
    vk::UniquePipeline pipeline;
    vk::UniquePipeline ms_pipeline; ///< for a multisampled depth

    /// `types` of the bindings from 0 on.
    void Create(vk::Device device, std::span<const vk::DescriptorType> types, u32 push_size,
                std::span<const u32> code, std::span<const u32> ms_code) {
        std::vector<vk::DescriptorSetLayoutBinding> bindings;
        for (const auto type : types) {
            bindings.push_back({.binding = u32(bindings.size()),
                                .descriptorType = type,
                                .descriptorCount = 1,
                                .stageFlags = vk::ShaderStageFlagBits::eCompute});
        }
        descriptors = Check(device.createDescriptorSetLayoutUnique({
            .flags = vk::DescriptorSetLayoutCreateFlagBits::ePushDescriptorKHR,
            .bindingCount = u32(bindings.size()),
            .pBindings = bindings.data(),
        }));
        const vk::PushConstantRange push{vk::ShaderStageFlagBits::eCompute, 0, push_size};
        layout = Check(device.createPipelineLayoutUnique({
            .setLayoutCount = 1,
            .pSetLayouts = &*descriptors,
            .pushConstantRangeCount = push_size ? 1u : 0u,
            .pPushConstantRanges = &push,
        }));
        const auto create = [&](std::span<const u32> shader) {
            const vk::UniqueShaderModule module{CompileSPV(shader, device), device};
            return Check(device.createComputePipelineUnique(
                {}, vk::ComputePipelineCreateInfo{
                        .stage = {.stage = vk::ShaderStageFlagBits::eCompute, .module = *module, .pName = "main"},
                        .layout = *layout,
                    }));
        };
        pipeline = create(code);
        ms_pipeline = create(ms_code);
    }
    [[nodiscard]] vk::Pipeline For(u32 samples) const {
        return samples > 1 ? *ms_pipeline : *pipeline;
    }

    [[nodiscard]] static vk::WriteDescriptorSet Write(u32 binding, vk::DescriptorType type,
                                                      const vk::DescriptorImageInfo& info) {
        return {.dstBinding = binding, .descriptorCount = 1, .descriptorType = type, .pImageInfo = &info};
    }
    [[nodiscard]] static vk::WriteDescriptorSet Write(u32 binding, vk::DescriptorType type,
                                                      const vk::DescriptorBufferInfo& info) {
        return {.dstBinding = binding, .descriptorCount = 1, .descriptorType = type, .pBufferInfo = &info};
    }
    /// The caller destroys it.
    [[nodiscard]] static vk::ImageView View(vk::Device device, const VideoCore::Image& image,
                                            vk::ImageAspectFlags aspect) {
        return Check(device.createImageView({
            .image = image.GetImage(),
            .viewType = vk::ImageViewType::e2D,
            .format = image.info.pixel_format,
            .subresourceRange = {aspect, 0, 1, 0, 1},
        }));
    }
};

} // namespace Vulkan
