// SPDX-License-Identifier: GPL-2.0-or-later
#include "video_core/renderer_vulkan/vk_photo_shadow.h"

#include <algorithm>

#include "video_core/buffer_cache/buffer_cache.h"
#include "video_core/host_shaders/photo_shadow_vert.h"
#include "video_core/renderer_vulkan/vk_instance.h"
#include "video_core/renderer_vulkan/vk_runtime.h"
#include "video_core/renderer_vulkan/vk_scheduler.h"
#include "video_core/renderer_vulkan/vk_shader_util.h"

namespace Vulkan {

namespace {

constexpr u32 MapSize = 1024; ///< also in photo_light.comp
constexpr u32 Faces = 6;
constexpr float Near = 0.05f;
constexpr vk::Format MapFormat = vk::Format::eD32Sfloat;

struct PushConstants {
    std::array<std::array<float, 4>, 3> to_lamp;
    std::array<float, 2> depth_param;
};

} // namespace

PhotoShadow::PhotoShadow(const Instance& instance_, Scheduler& scheduler_,
                         VideoCore::BufferCache& buffer_cache_, Runtime& runtime_)
    : instance{instance_}, scheduler{scheduler_}, buffer_cache{buffer_cache_}, runtime{runtime_} {}

PhotoShadow::~PhotoShadow() = default;

void PhotoShadow::Add(const Caster& caster) {
    if (std::ranges::find(casters, caster) == casters.end()) {
        casters.push_back(caster);
    }
}

void PhotoShadow::Create() {
    const auto device = instance.GetDevice();
    image = VideoCore::UniqueImage(device, instance.GetAllocator());
    image.Create(vk::ImageCreateInfo{
        .flags = vk::ImageCreateFlagBits::eCubeCompatible,
        .imageType = vk::ImageType::e2D,
        .format = MapFormat,
        .extent = {MapSize, MapSize, 1},
        .mipLevels = 1,
        .arrayLayers = Faces,
        .samples = vk::SampleCountFlagBits::e1,
        .tiling = vk::ImageTiling::eOptimal,
        .usage =
            vk::ImageUsageFlagBits::eDepthStencilAttachment | vk::ImageUsageFlagBits::eSampled,
        .initialLayout = vk::ImageLayout::eUndefined,
    });
    const auto view = [&](vk::ImageViewType type) {
        return Check(device.createImageViewUnique({
            .image = image,
            .viewType = type,
            .format = MapFormat,
            .subresourceRange = {vk::ImageAspectFlagBits::eDepth, 0, 1, 0, Faces},
        }));
    };
    cube_view = view(vk::ImageViewType::eCube);
    layers_view = view(vk::ImageViewType::e2DArray);
    sampler = Check(device.createSamplerUnique({
        .magFilter = vk::Filter::eLinear,
        .minFilter = vk::Filter::eLinear,
        .addressModeU = vk::SamplerAddressMode::eClampToEdge,
        .addressModeV = vk::SamplerAddressMode::eClampToEdge,
        .addressModeW = vk::SamplerAddressMode::eClampToEdge,
        .compareEnable = true,
        .compareOp = vk::CompareOp::eLessOrEqual,
    }));
    shader = vk::UniqueShaderModule{CompileSPV(PHOTO_SHADOW_VERT, device), device};
    const vk::PushConstantRange range{.stageFlags = vk::ShaderStageFlagBits::eVertex,
                                      .offset = 0,
                                      .size = sizeof(PushConstants)};
    layout = Check(device.createPipelineLayoutUnique({
        .pushConstantRangeCount = 1,
        .pPushConstantRanges = &range,
    }));
}

vk::Pipeline PhotoShadow::Pipeline(vk::Format format) {
    for (const auto& [key, pipeline] : pipelines) {
        if (key == format) {
            return *pipeline;
        }
    }
    const vk::PipelineShaderStageCreateInfo stage{.stage = vk::ShaderStageFlagBits::eVertex,
                                                  .module = *shader,
                                                  .pName = "main"};
    // The stride comes with each buffer.
    const vk::VertexInputBindingDescription binding{
        .binding = 0, .stride = 0, .inputRate = vk::VertexInputRate::eVertex};
    const vk::VertexInputAttributeDescription attribute{
        .location = 0, .binding = 0, .format = format, .offset = 0};
    const vk::PipelineVertexInputStateCreateInfo vertex_input{
        .vertexBindingDescriptionCount = 1,
        .pVertexBindingDescriptions = &binding,
        .vertexAttributeDescriptionCount = 1,
        .pVertexAttributeDescriptions = &attribute,
    };
    const vk::PipelineInputAssemblyStateCreateInfo input_assembly{
        .topology = vk::PrimitiveTopology::eTriangleList};
    const vk::Viewport viewport{0.0f, 0.0f, float(MapSize), float(MapSize), 0.0f, 1.0f};
    const vk::Rect2D scissor{{0, 0}, {MapSize, MapSize}};
    const vk::PipelineViewportStateCreateInfo viewport_info{
        .viewportCount = 1,
        .pViewports = &viewport,
        .scissorCount = 1,
        .pScissors = &scissor,
    };
    const vk::PipelineRasterizationStateCreateInfo raster{.lineWidth = 1.0f};
    const vk::PipelineMultisampleStateCreateInfo multisampling{
        .rasterizationSamples = vk::SampleCountFlagBits::e1};
    const vk::PipelineDepthStencilStateCreateInfo depth_state{
        .depthTestEnable = true,
        .depthWriteEnable = true,
        .depthCompareOp = vk::CompareOp::eLess,
    };
    const vk::PipelineColorBlendStateCreateInfo color_blending{};
    const std::array dynamic_states{vk::DynamicState::ePrimitiveTopology,
                                    vk::DynamicState::eVertexInputBindingStride};
    const vk::PipelineDynamicStateCreateInfo dynamic_info{
        .dynamicStateCount = u32(dynamic_states.size()), .pDynamicStates = dynamic_states.data()};
    const vk::PipelineRenderingCreateInfo rendering{.depthAttachmentFormat = MapFormat};
    auto pipeline = Check(instance.GetDevice().createGraphicsPipelineUnique(
        VK_NULL_HANDLE, vk::GraphicsPipelineCreateInfo{
                            .pNext = &rendering,
                            .stageCount = 1,
                            .pStages = &stage,
                            .pVertexInputState = &vertex_input,
                            .pInputAssemblyState = &input_assembly,
                            .pViewportState = &viewport_info,
                            .pRasterizationState = &raster,
                            .pMultisampleState = &multisampling,
                            .pDepthStencilState = &depth_state,
                            .pColorBlendState = &color_blending,
                            .pDynamicState = &dynamic_info,
                            .layout = *layout,
                        }));
    return *pipelines.emplace_back(format, std::move(pipeline)).second;
}

std::array<float, 2> PhotoShadow::Render(const Photo::Camera& camera, const Photo::Vec3& lamp,
                                         float range) {
    if (!image) {
        Create();
    }
    struct Buffers {
        vk::Buffer vertices, indices;
        u64 vertex_offset, index_offset;
    };
    // Looked up again here: the handles of the game's own draws may be gone by now.
    std::vector<Buffers> buffers;
    buffers.reserve(casters.size());
    bool barrier = false;
    for (const Caster& c : casters) {
        const u32 index_bytes = c.index_count * (c.index_type == vk::IndexType::eUint16 ? 2 : 4);
        const auto [vertices, vertex_offset] =
            buffer_cache.ObtainBuffer(c.vertices, c.vertex_size, false);
        barrier |= runtime.IsBufferAccessed(vertices, vertex_offset, c.vertex_size);
        const vk::Buffer vertex_handle = vertices->Handle();
        const auto [indices, index_offset] =
            buffer_cache.ObtainBuffer(c.indices, index_bytes, false);
        barrier |= runtime.IsBufferAccessed(indices, index_offset, index_bytes);
        buffers.push_back({vertex_handle, indices->Handle(), vertex_offset, index_offset});
    }
    scheduler.EndRendering();
    if (barrier) {
        runtime.FlushBarriers();
    }

    const float far = std::max(range, Near * 2.0f);
    const std::array<float, 2> depth_param{far / (far - Near), -far * Near / (far - Near)};
    const auto cmdbuf = scheduler.CommandBuffer();
    const auto transition = [&](vk::ImageLayout from, vk::ImageLayout to,
                                vk::PipelineStageFlags2 src_stage, vk::AccessFlags2 src_access,
                                vk::PipelineStageFlags2 dst_stage, vk::AccessFlags2 dst_access) {
        const vk::ImageMemoryBarrier2 image_barrier{
            .srcStageMask = src_stage,
            .srcAccessMask = src_access,
            .dstStageMask = dst_stage,
            .dstAccessMask = dst_access,
            .oldLayout = from,
            .newLayout = to,
            .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
            .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
            .image = image,
            .subresourceRange = {vk::ImageAspectFlagBits::eDepth, 0, 1, 0, Faces},
        };
        cmdbuf.pipelineBarrier2(
            {.imageMemoryBarrierCount = 1, .pImageMemoryBarriers = &image_barrier});
    };
    const auto depth_stages = vk::PipelineStageFlagBits2::eEarlyFragmentTests |
                              vk::PipelineStageFlagBits2::eLateFragmentTests;
    transition(vk::ImageLayout::eUndefined, vk::ImageLayout::eDepthAttachmentOptimal,
               vk::PipelineStageFlagBits2::eComputeShader, {}, depth_stages,
               vk::AccessFlagBits2::eDepthStencilAttachmentRead |
                   vk::AccessFlagBits2::eDepthStencilAttachmentWrite);
    const vk::RenderingAttachmentInfo depth_attachment{
        .imageView = *layers_view,
        .imageLayout = vk::ImageLayout::eDepthAttachmentOptimal,
        .loadOp = vk::AttachmentLoadOp::eClear,
        .storeOp = vk::AttachmentStoreOp::eStore,
        .clearValue = vk::ClearValue{.depthStencil = vk::ClearDepthStencilValue{.depth = 1.0f}},
    };
    cmdbuf.beginRendering(vk::RenderingInfo{
        .renderArea = {{0, 0}, {MapSize, MapSize}},
        .layerCount = Faces,
        .pDepthAttachment = &depth_attachment,
    });
    vk::Pipeline bound{};
    for (std::size_t i = 0; i < casters.size(); ++i) {
        const Caster& c = casters[i];
        if (const auto pipeline = Pipeline(c.format); pipeline != bound) {
            cmdbuf.bindPipeline(vk::PipelineBindPoint::eGraphics, pipeline);
            bound = pipeline;
        }
        const PushConstants push{.to_lamp = Photo::ToLamp(camera, lamp, c.model),
                                 .depth_param = depth_param};
        const vk::DeviceSize offset = buffers[i].vertex_offset, size = c.vertex_size,
                             stride = c.stride;
        cmdbuf.bindVertexBuffers2(0, 1, &buffers[i].vertices, &offset, &size, &stride);
        cmdbuf.bindIndexBuffer(buffers[i].indices, buffers[i].index_offset, c.index_type);
        cmdbuf.setPrimitiveTopology(c.topology);
        cmdbuf.pushConstants(*layout, vk::ShaderStageFlagBits::eVertex, 0, sizeof(push), &push);
        cmdbuf.drawIndexed(c.index_count, Faces, 0, c.first_vertex, 0);
    }
    cmdbuf.endRendering();
    transition(vk::ImageLayout::eDepthAttachmentOptimal, vk::ImageLayout::eShaderReadOnlyOptimal,
               depth_stages, vk::AccessFlagBits2::eDepthStencilAttachmentWrite,
               vk::PipelineStageFlagBits2::eComputeShader,
               vk::AccessFlagBits2::eShaderSampledRead);
    // The game's next draw sets its own viewport and the rest again.
    scheduler.GetDynamicState().Invalidate();
    return depth_param;
}

} // namespace Vulkan
