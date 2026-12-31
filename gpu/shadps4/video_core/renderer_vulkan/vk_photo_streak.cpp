// SPDX-License-Identifier: GPL-2.0-or-later
#include "video_core/renderer_vulkan/vk_photo_streak.h"

#include <algorithm>
#include <array>

#include "video_core/buffer_cache/buffer_cache.h"
#include "video_core/host_shaders/photo_streak_comp.h"
#include "video_core/host_shaders/photo_streak_ms_comp.h"
#include "video_core/renderer_vulkan/vk_gpu_profiler.h"
#include "video_core/renderer_vulkan/vk_instance.h"
#include "video_core/renderer_vulkan/vk_runtime.h"
#include "video_core/renderer_vulkan/vk_scheduler.h"

namespace Vulkan {

namespace {

/// The uniform buffer of photo_streak.comp.
struct Constants {
    using Vec4 = std::array<float, 4>;
    struct Tube {
        Vec4 from, to; ///< from the camera, right, up and forward; from's w: Photo::Tube::radius
    };
    struct Streak {
        Vec4 color; ///< w: how far a sheet's tubes are apart in the middle
        Vec4 end_color; ///< of a sheet's other half
        std::array<s32, 4> tubes; ///< the first one, how many, 1: a sheet
    };
    std::array<Tube, Photo::MaxLamps * Photo::MaxTubes> tubes;
    std::array<Streak, Photo::MaxLamps> streaks;
    std::array<float, 2> view_scale;
    std::array<float, 2> depth_param;
    std::array<s32, 2> size;
    std::array<s32, 2> first;
    s32 count;
    float brightest;
    std::array<s32, 2> unused;
};
static_assert(sizeof(Constants) == 32 * 1320 + 48 * 8 + 48);

/// The part of the picture the tubes are in, from 0 to 1 on both axes.
struct Area {
    std::array<float, 2> low{1, 1}, high{0, 0};

    void Add(const Photo::Vec3& view, float radius, const Photo::Camera& camera) {
        constexpr float Near = 0.2f;
        if (view[2] - radius < Near) { // beside the camera it can be anywhere
            low = {0, 0};
            high = {1, 1};
            return;
        }
        const std::array middle{view[0] * camera.scale_x, -view[1] * camera.scale_y};
        const std::array scale{camera.scale_x, camera.scale_y};
        for (int i = 0; i < 2; ++i) {
            const float at = middle[i] / view[2] * 0.5f + 0.5f;
            const float around = 4.0f * radius * scale[i] / (view[2] - radius) + 0.01f;
            low[i] = std::clamp(std::min(low[i], at - around), 0.0f, 1.0f);
            high[i] = std::clamp(std::max(high[i], at + around), 0.0f, 1.0f);
        }
    }
};

} // namespace

void PhotoStreak::Prepare() {
    if (!pass.pipeline) {
        using enum vk::DescriptorType;
        static constexpr std::array Types{eSampledImage, eStorageImage, eUniformBuffer};
        pass.Create(instance.GetDevice(), Types, 0, PHOTO_STREAK_COMP, PHOTO_STREAK_MS_COMP);
    }
}

void PhotoStreak::Render(VideoCore::Image& color, vk::ImageView color_view, vk::ImageView depth_view,
                         u32 depth_samples, const Photo::Camera& camera, const Photo::Lighting& lighting,
                         float brightest) {
    const u32 width = color.info.size.width, height = color.info.size.height;
    Constants constants{};
    Area area;
    s32 used = 0;
    for (int n = 0; n < lighting.count; ++n) {
        const auto& lamp = lighting.lamps[n];
        const auto tubes = Photo::StreakOf(lamp);
        if (tubes.empty()) {
            continue;
        }
        float length = 0;
        for (std::size_t i = 1; i < tubes.size(); ++i) {
            length += Photo::Length(Photo::Plus(Photo::Mix(tubes[i].from, tubes[i].to, 0.5f),
                                                Photo::Mix(tubes[i - 1].from, tubes[i - 1].to, 0.5f), -1.0f));
        }
        constants.streaks[constants.count++] = {
            .color = {lamp.streak[0], lamp.streak[1], lamp.streak[2], length / float(tubes.size())},
            .end_color = {lamp.end_streak[0], lamp.end_streak[1], lamp.end_streak[2], 0.0f},
            .tubes = {used, s32(tubes.size()), lamp.shape == Photo::Lamp::Ball ? 0 : 1, 0},
        };
        for (const auto& tube : tubes) {
            const auto from = camera.ToView(tube.from), to = camera.ToView(tube.to);
            constants.tubes[used++] = {{from[0], from[1], from[2], tube.radius}, {to[0], to[1], to[2], 0.0f}};
            area.Add(from, tube.radius, camera);
            area.Add(to, tube.radius, camera);
        }
    }
    const std::array size{s32(width), s32(height)};
    std::array<u32, 2> groups{};
    for (int i = 0; i < 2; ++i) {
        constants.first[i] = s32(area.low[i] * float(size[i]));
        groups[i] = u32(std::max(s32(area.high[i] * float(size[i])) + 1 - constants.first[i], 0) + 7) / 8;
    }
    if (constants.count == 0 || area.low[0] >= area.high[0] || area.low[1] >= area.high[1]) {
        return;
    }
    constants.view_scale = {1.0f / camera.scale_x, 1.0f / camera.scale_y};
    constants.depth_param = {camera.depth_scale, camera.depth_offset};
    constants.size = size;
    constants.brightest = brightest;
    Prepare();

    // What the lamps wrote is read.
    runtime.Transit(&color, vk::ImageLayout::eGeneral, vk::PipelineStageFlagBits2::eComputeShader,
                    vk::AccessFlagBits2::eShaderRead | vk::AccessFlagBits2::eShaderWrite);
    runtime.FlushBarriers();
    auto& stream = buffer_cache.GetStreamBuffer();
    const u64 offset = stream.Copy(&constants, sizeof(constants), instance.UniformMinAlignment());
    if (auto* profiler = GpuProfiler::Get()) {
        profiler->Mark(0x7068'6f74'6f03ull, [] { return "photo mode: streaks"; });
    }
    // Runs on the recording thread, so it owns all it uses.
    scheduler.Record([=, uniforms = stream.Handle(), layout = *pass.layout,
                      pipeline = pass.For(depth_samples)](vk::CommandBuffer cmdbuf) {
        PhotoCompute::Run(cmdbuf, layout, pipeline,
                          {PhotoCompute::Sampled(depth_view), PhotoCompute::Storage(color_view),
                           {vk::DescriptorType::eUniformBuffer, {}, {uniforms, offset, sizeof(Constants)}}},
                          {}, groups[0] * 8, groups[1] * 8);
    });
}

} // namespace Vulkan
