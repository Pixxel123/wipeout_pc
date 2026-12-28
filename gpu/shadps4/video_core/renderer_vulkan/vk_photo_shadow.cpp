// SPDX-License-Identifier: GPL-2.0-or-later
#include "video_core/renderer_vulkan/vk_photo_shadow.h"

#include "video_core/buffer_cache/buffer_cache.h"
#include "video_core/host_shaders/photo_shadow_vert.h"
#include "video_core/renderer_vulkan/vk_gpu_profiler.h"
#include "video_core/renderer_vulkan/vk_instance.h"
#include "video_core/renderer_vulkan/vk_runtime.h"
#include "video_core/renderer_vulkan/vk_scheduler.h"
#include "video_core/renderer_vulkan/vk_shader_util.h"

namespace Vulkan {

namespace {

constexpr u32 MapSize = 1024;
constexpr u32 Faces = 6;
constexpr u32 Layers = Faces * Photo::MaxLamps;
constexpr vk::Format MapFormat = vk::Format::eD32Sfloat;
constexpr vk::ImageSubresourceRange Whole{vk::ImageAspectFlagBits::eDepth, 0, 1, 0, Layers};

using Lamps = std::array<std::array<float, 4>, Photo::MaxLamps>;
struct PushConstants {
    std::array<std::array<float, 4>, 3> to_world;
    Lamps lamps;
};
static_assert(sizeof(PushConstants) == 128); // all that Vulkan promises

/// Neighbouring lamps, drawn together.
struct Run {
    u32 first, count;
};

struct CasterDraw {
    vk::Pipeline pipeline;
    vk::Buffer vertices, indices;
    vk::DeviceSize vertex_offset, vertex_size, stride, index_offset;
    vk::IndexType index_type;
    vk::PrimitiveTopology topology;
    u32 index_count;
    s32 first_vertex;
    std::array<std::array<float, 4>, 3> to_world;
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
        .arrayLayers = Layers,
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
            .subresourceRange = Whole,
        }));
    };
    cubes_view = view(vk::ImageViewType::eCubeArray);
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

void PhotoShadow::Render(std::span<const std::optional<View>> views) {
    std::vector<Run> runs;
    u32 count = 0;
    for (u32 i = 0; i < views.size(); ++i) {
        if (!views[i] || (views[i]->frame == 0 && drawn[i] == views[i])) {
            continue;
        }
        if (!runs.empty() && runs.back().first + runs.back().count == i) {
            ++runs.back().count;
        } else {
            runs.push_back({i, 1});
        }
        drawn[i] = views[i];
        ++count;
    }
    if (casters.empty()) {
        drawn = {}; // none were wanted yet when this frame drew them
    }
    const bool first_time = !image;
    if (first_time) {
        Create();
    } else if (!count) {
        return;
    }
    maps_drawn += count;

    // Near the lamps the world's coordinates are large, so all is measured from one of them.
    const Photo::Vec3 origin = count ? views[runs.front().first]->position : Photo::Vec3{};
    Lamps lamps{};
    for (u32 i = 0; i < views.size(); ++i) {
        if (views[i]) {
            const auto& p = views[i]->position;
            lamps[i] = {p[0] - origin[0], p[1] - origin[1], p[2] - origin[2], Far(views[i]->range)};
        }
    }
    std::vector<CasterDraw> draws;
    bool barrier = false;
    if (count) {
        draws.reserve(casters.size());
        for (const Caster& c : casters) {
            // Looked up again here: the handles of the game's own draws may be gone by now.
            const u32 index_bytes =
                c.index_count * (c.index_type == vk::IndexType::eUint16 ? 2 : 4);
            const auto [vertices, vertex_offset] =
                buffer_cache.ObtainBuffer(c.vertices, c.vertex_size, false);
            barrier |= runtime.IsBufferAccessed(vertices, vertex_offset, c.vertex_size);
            const vk::Buffer vertex_handle = vertices->Handle();
            const auto [indices, index_offset] =
                buffer_cache.ObtainBuffer(c.indices, index_bytes, false);
            barrier |= runtime.IsBufferAccessed(indices, index_offset, index_bytes);
            draws.push_back({
                .pipeline = Pipeline(c.format),
                .vertices = vertex_handle,
                .indices = indices->Handle(),
                .vertex_offset = vertex_offset,
                .vertex_size = c.vertex_size,
                .stride = c.stride,
                .index_offset = index_offset,
                .index_type = c.index_type,
                .topology = c.topology,
                .index_count = c.index_count,
                .first_vertex = c.first_vertex,
                .to_world = Photo::FromOrigin(origin, c.model),
            });
        }
    }
    scheduler.EndRendering();
    if (barrier) {
        runtime.FlushBarriers();
    }
    if (auto* profiler = GpuProfiler::Get()) {
        profiler->Mark(0x7068'6f74'6f01ull, [] { return "photo mode: shadow maps"; });
    }
    // Maps not drawn now are kept, unless there are none yet.
    scheduler.Record([first_time, lamps, layers = u32(views.size()) * Faces,
                      all = count == views.size(), runs = std::move(runs),
                      draws = std::move(draws), map = vk::Image(image), view = *layers_view,
                      layout = *layout](vk::CommandBuffer cmdbuf) {
        const auto transition = [&](vk::ImageLayout from, vk::ImageLayout to,
                                    vk::PipelineStageFlags2 src_stage,
                                    vk::AccessFlags2 src_access, vk::PipelineStageFlags2 dst_stage,
                                    vk::AccessFlags2 dst_access) {
            const vk::ImageMemoryBarrier2 image_barrier{
                .srcStageMask = src_stage,
                .srcAccessMask = src_access,
                .dstStageMask = dst_stage,
                .dstAccessMask = dst_access,
                .oldLayout = from,
                .newLayout = to,
                .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
                .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
                .image = map,
                .subresourceRange = Whole,
            };
            cmdbuf.pipelineBarrier2(
                {.imageMemoryBarrierCount = 1, .pImageMemoryBarriers = &image_barrier});
        };
        const auto depth_stages = vk::PipelineStageFlagBits2::eEarlyFragmentTests |
                                  vk::PipelineStageFlagBits2::eLateFragmentTests;
        transition(first_time ? vk::ImageLayout::eUndefined
                              : vk::ImageLayout::eShaderReadOnlyOptimal,
                   vk::ImageLayout::eDepthAttachmentOptimal,
                   vk::PipelineStageFlagBits2::eComputeShader, {}, depth_stages,
                   vk::AccessFlagBits2::eDepthStencilAttachmentRead |
                       vk::AccessFlagBits2::eDepthStencilAttachmentWrite);
        if (!runs.empty()) {
            const vk::ClearValue clear{.depthStencil = vk::ClearDepthStencilValue{.depth = 1.0f}};
            const vk::Rect2D area{{0, 0}, {MapSize, MapSize}};
            const vk::RenderingAttachmentInfo depth_attachment{
                .imageView = view,
                .imageLayout = vk::ImageLayout::eDepthAttachmentOptimal,
                .loadOp = all ? vk::AttachmentLoadOp::eClear : vk::AttachmentLoadOp::eLoad,
                .storeOp = vk::AttachmentStoreOp::eStore,
                .clearValue = clear,
            };
            cmdbuf.beginRendering(vk::RenderingInfo{
                .renderArea = area,
                .layerCount = layers,
                .pDepthAttachment = &depth_attachment,
            });
            for (const Run& run : runs) {
                if (!all) {
                    const vk::ClearAttachment attachment{
                        .aspectMask = vk::ImageAspectFlagBits::eDepth, .clearValue = clear};
                    const vk::ClearRect rect{area, run.first * Faces, run.count * Faces};
                    cmdbuf.clearAttachments(attachment, rect);
                }
            }
            vk::Pipeline bound{};
            for (const CasterDraw& d : draws) {
                if (d.pipeline != bound) {
                    cmdbuf.bindPipeline(vk::PipelineBindPoint::eGraphics, d.pipeline);
                    bound = d.pipeline;
                }
                cmdbuf.bindVertexBuffers2(0, 1, &d.vertices, &d.vertex_offset, &d.vertex_size,
                                          &d.stride);
                cmdbuf.bindIndexBuffer(d.indices, d.index_offset, d.index_type);
                cmdbuf.setPrimitiveTopology(d.topology);
                const PushConstants push{.to_world = d.to_world, .lamps = lamps};
                cmdbuf.pushConstants(layout, vk::ShaderStageFlagBits::eVertex, 0, sizeof(push),
                                     &push);
                for (const Run& run : runs) {
                    cmdbuf.drawIndexed(d.index_count, run.count * Faces, 0, d.first_vertex,
                                       run.first * Faces);
                }
            }
            cmdbuf.endRendering();
        }
        transition(vk::ImageLayout::eDepthAttachmentOptimal,
                   vk::ImageLayout::eShaderReadOnlyOptimal, depth_stages,
                   vk::AccessFlagBits2::eDepthStencilAttachmentWrite,
                   vk::PipelineStageFlagBits2::eComputeShader,
                   vk::AccessFlagBits2::eShaderSampledRead);
    });
    // The game's next draw sets its own viewport and the rest again.
    scheduler.GetDynamicState().Invalidate();
}

} // namespace Vulkan
