// SPDX-License-Identifier: GPL-2.0-or-later
#include "video_core/renderer_vulkan/vk_photo_shadow.h"

#include <algorithm>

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

using Lamps = std::array<std::array<float, 4>, Photo::MaxLamps>;
struct PushConstants {
    std::array<std::array<float, 4>, 3> to_world;
    Lamps lamps;
};
static_assert(sizeof(PushConstants) == 128); // all that Vulkan promises

/// Neighbouring lamps, drawn together.
struct Run {
    u32 first, count;
    /// The wanted faces, as spans of the instances that photo_shadow.vert draws them with.
    std::vector<std::pair<u32, u32>> faces;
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

constexpr auto DepthStages = vk::PipelineStageFlagBits2::eEarlyFragmentTests |
                             vk::PipelineStageFlagBits2::eLateFragmentTests;

void Transition(vk::CommandBuffer cmdbuf, vk::Image map, vk::ImageLayout from, vk::ImageLayout to,
                vk::PipelineStageFlags2 src_stage, vk::AccessFlags2 src_access,
                vk::PipelineStageFlags2 dst_stage, vk::AccessFlags2 dst_access, u32 layer,
                u32 layers) {
    const vk::ImageMemoryBarrier2 barrier{
        .srcStageMask = src_stage,
        .srcAccessMask = src_access,
        .dstStageMask = dst_stage,
        .dstAccessMask = dst_access,
        .oldLayout = from,
        .newLayout = to,
        .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
        .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
        .image = map,
        .subresourceRange = {vk::ImageAspectFlagBits::eDepth, 0, 1, layer, layers},
    };
    cmdbuf.pipelineBarrier2({.imageMemoryBarrierCount = 1, .pImageMemoryBarriers = &barrier});
}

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
    cubes_view = View(vk::ImageViewType::eCubeArray, 0, Layers);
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
    // The light pass binds all of them, drawn or not.
    scheduler.EndRendering();
    scheduler.Record([map = vk::Image(image)](vk::CommandBuffer cmdbuf) {
        Transition(cmdbuf, map, vk::ImageLayout::eUndefined, vk::ImageLayout::eShaderReadOnlyOptimal,
                   {}, {}, DepthStages | vk::PipelineStageFlagBits2::eComputeShader,
                   vk::AccessFlagBits2::eDepthStencilAttachmentWrite |
                       vk::AccessFlagBits2::eShaderSampledRead,
                   0, Layers);
    });
}

void PhotoShadow::Prepare() {
    if (!image) {
        Create();
    }
    for (const Caster& caster : casters) {
        Pipeline(caster.format);
    }
}

vk::UniqueImageView PhotoShadow::View(vk::ImageViewType type, u32 layer, u32 layers) {
    return Check(instance.GetDevice().createImageViewUnique({
        .image = image,
        .viewType = type,
        .format = MapFormat,
        .subresourceRange = {vk::ImageAspectFlagBits::eDepth, 0, 1, layer, layers},
    }));
}

vk::ImageView PhotoShadow::Target(u32 first, u32 count) {
    auto& target = targets[first * Photo::MaxLamps + count - 1];
    if (!target) {
        target = View(vk::ImageViewType::e2DArray, first * Faces, count * Faces);
    }
    return *target;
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

void PhotoShadow::Render(std::span<const std::optional<Source>> sources) {
    std::vector<Run> runs;
    for (u32 i = 0; i < sources.size(); ++i) {
        if (!sources[i] || (sources[i]->frame == 0 && drawn[i] == sources[i])) {
            continue;
        }
        if (!runs.empty() && runs.back().first + runs.back().count == i) {
            ++runs.back().count;
        } else {
            runs.push_back({i, 1, {}});
        }
        auto& faces = runs.back().faces;
        for (u32 bit = 0; bit < Faces; ++bit) {
            const u32 face = (runs.back().count - 1) * Faces + bit;
            if (!(sources[i]->faces >> bit & 1)) {
                continue;
            }
            if (!faces.empty() && faces.back().first + faces.back().second == face) {
                ++faces.back().second;
            } else {
                faces.emplace_back(face, 1);
            }
        }
        drawn[i] = sources[i];
    }
    if (casters.empty()) {
        drawn = {}; // none were wanted yet when this frame drew them
    }
    if (!image) {
        Create();
    }
    if (runs.empty()) {
        return;
    }

    // Near the lamps the world's coordinates are large, so all is measured from one of them.
    const Photo::Vec3 origin = sources[runs.front().first]->position;
    Lamps lamps{};
    for (u32 i = 0; i < sources.size(); ++i) {
        if (sources[i]) {
            const auto& p = sources[i]->position;
            lamps[i] = {p[0] - origin[0], p[1] - origin[1], p[2] - origin[2], Far(sources[i]->range)};
        }
    }
    std::vector<CasterDraw> draws;
    bool barrier = false;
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
    scheduler.EndRendering();
    if (barrier) {
        runtime.FlushBarriers();
    }
    if (auto* profiler = GpuProfiler::Get()) {
        profiler->Mark(0x7068'6f74'6f01ull, [] { return "photo mode: shadow maps"; });
    }
    std::vector<vk::ImageView> targets;
    for (const Run& run : runs) {
        targets.push_back(Target(run.first, run.count));
    }
    // Only the layers drawn now change their layout: that of all maps costs more than a map.
    scheduler.Record([lamps, runs = std::move(runs), targets = std::move(targets),
                      draws = std::move(draws), map = vk::Image(image),
                      layout = *layout](vk::CommandBuffer cmdbuf) {
        for (std::size_t i = 0; i < runs.size(); ++i) {
            const u32 layer = runs[i].first * Faces, layers = runs[i].count * Faces;
            Transition(cmdbuf, map, vk::ImageLayout::eUndefined, vk::ImageLayout::eDepthAttachmentOptimal,
                       vk::PipelineStageFlagBits2::eComputeShader | DepthStages, {}, DepthStages,
                       vk::AccessFlagBits2::eDepthStencilAttachmentRead |
                           vk::AccessFlagBits2::eDepthStencilAttachmentWrite,
                       layer, layers);
            const vk::RenderingAttachmentInfo depth_attachment{
                .imageView = targets[i],
                .imageLayout = vk::ImageLayout::eDepthAttachmentOptimal,
                .loadOp = vk::AttachmentLoadOp::eClear,
                .storeOp = vk::AttachmentStoreOp::eStore,
                .clearValue =
                    vk::ClearValue{.depthStencil = vk::ClearDepthStencilValue{.depth = 1.0f}},
            };
            cmdbuf.beginRendering(vk::RenderingInfo{
                .renderArea = {{0, 0}, {MapSize, MapSize}},
                .layerCount = layers,
                .pDepthAttachment = &depth_attachment,
            });
            PushConstants push{};
            std::copy_n(lamps.begin() + runs[i].first, runs[i].count, push.lamps.begin());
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
                push.to_world = d.to_world;
                cmdbuf.pushConstants(layout, vk::ShaderStageFlagBits::eVertex, 0, sizeof(push),
                                     &push);
                for (const auto& [first, count] : runs[i].faces) {
                    cmdbuf.drawIndexed(d.index_count, count, 0, d.first_vertex, first);
                }
            }
            cmdbuf.endRendering();
            Transition(cmdbuf, map, vk::ImageLayout::eDepthAttachmentOptimal,
                       vk::ImageLayout::eShaderReadOnlyOptimal, DepthStages,
                       vk::AccessFlagBits2::eDepthStencilAttachmentWrite,
                       vk::PipelineStageFlagBits2::eComputeShader,
                       vk::AccessFlagBits2::eShaderSampledRead, layer, layers);
        }
    });
    // The game's next draw sets its own viewport and the rest again.
    scheduler.GetDynamicState().Invalidate();
}

} // namespace Vulkan
