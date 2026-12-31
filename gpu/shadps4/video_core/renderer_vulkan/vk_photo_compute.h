// SPDX-License-Identifier: GPL-2.0-or-later
// wipeout: a compute pass of photo mode over its scene, whose depth can be multisampled.
#pragma once

#include <cstddef>
#include <initializer_list>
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

    /// `types` of the bindings from 0 on. No `ms_code`: it does not read the depth.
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
        if (!ms_code.empty()) {
            ms_pipeline = create(ms_code);
        }
    }
    [[nodiscard]] vk::Pipeline For(u32 samples) const {
        return samples > 1 ? *ms_pipeline : *pipeline;
    }

    /// What a pass has at one of its bindings.
    struct Bound {
        vk::DescriptorType type;
        vk::DescriptorImageInfo image{};
        vk::DescriptorBufferInfo buffer{};
    };
    [[nodiscard]] static Bound Sampled(vk::ImageView view) {
        return {vk::DescriptorType::eSampledImage, {{}, view, vk::ImageLayout::eShaderReadOnlyOptimal}};
    }
    [[nodiscard]] static Bound Storage(vk::ImageView view) {
        return {vk::DescriptorType::eStorageImage, {{}, view, vk::ImageLayout::eGeneral}};
    }
    /// On the recording thread: runs over all pixels, with `bound` at the bindings from 0 on.
    static void Run(vk::CommandBuffer cmdbuf, vk::PipelineLayout layout, vk::Pipeline pipeline,
                    std::initializer_list<Bound> bound, std::span<const std::byte> push, u32 width, u32 height) {
        std::vector<vk::WriteDescriptorSet> writes;
        for (const auto& [type, image, buffer] : bound) {
            writes.push_back({.dstBinding = u32(writes.size()),
                              .descriptorCount = 1,
                              .descriptorType = type,
                              .pImageInfo = &image,
                              .pBufferInfo = &buffer});
        }
        cmdbuf.bindPipeline(vk::PipelineBindPoint::eCompute, pipeline);
        cmdbuf.pushDescriptorSetKHR(vk::PipelineBindPoint::eCompute, layout, 0, writes);
        if (!push.empty()) {
            cmdbuf.pushConstants(layout, vk::ShaderStageFlagBits::eCompute, 0, u32(push.size()), push.data());
        }
        cmdbuf.dispatch((width + 7) / 8, (height + 7) / 8, 1);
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
