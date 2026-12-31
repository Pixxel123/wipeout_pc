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
        Vec4 end_color; ///< of a sheet's other half; w: the parts of the bar
        Vec4 lamp, end_lamp; ///< its own light, for what the ships mirror; lamp's w: its range
        Vec4 around; ///< a ball with all of it: the middle as the tubes, and the radius
        std::array<s32, 4> tubes; ///< the first one, how many, 1: a sheet, 1: the ships do not mirror it
    };
    std::array<Tube, Photo::MaxLamps * Photo::MaxTubes> tubes;
    std::array<Streak, Photo::MaxLamps> streaks;
    std::array<Vec4, 3> axes; ///< the camera's right, up and forward in the world
    std::array<float, 2> view_scale;
    std::array<float, 2> depth_param;
    std::array<s32, 2> size;
    s32 count;
    float brightest;
    float sharp;
    std::array<float, 3> unused;
};
static_assert(sizeof(Constants) == 32 * 1320 + 96 * 8 + 96);

} // namespace

void PhotoStreak::Prepare() {
    if (!pass.pipeline) {
        using enum vk::DescriptorType;
        static constexpr std::array Types{eSampledImage, eStorageImage, eUniformBuffer, eSampledImage,
                                          eStorageImage};
        pass.Create(instance.GetDevice(), Types, 0, PHOTO_STREAK_COMP, PHOTO_STREAK_MS_COMP);
    }
}

void PhotoStreak::Render(VideoCore::Image& color, VideoCore::Image* distance, const Views& views,
                         const Photo::Camera& camera, const Photo::Camera& rest, const Photo::Lighting& lighting,
                         float brightest, float sharp) {
    const u32 width = color.info.size.width, height = color.info.size.height;
    Constants constants{};
    s32 used = 0;
    for (int n = 0; n < lighting.count; ++n) {
        const auto& lamp = lighting.lamps[n];
        const auto tubes = Photo::StreakOf(lamp);
        if (tubes.empty()) {
            continue;
        }
        float length = 0;
        for (std::size_t i = 1; i < tubes.size(); ++i) {
            // Of both ends: the middle of a bar can turn in its place.
            length += 0.5f * (Photo::Length(Photo::Plus(tubes[i].from, tubes[i - 1].from, -1.0f)) +
                              Photo::Length(Photo::Plus(tubes[i].to, tubes[i - 1].to, -1.0f)));
        }
        constants.streaks[constants.count++] = {
            .color = {lamp.streak[0], lamp.streak[1], lamp.streak[2], length / float(tubes.size())},
            .end_color = {lamp.end_streak[0], lamp.end_streak[1], lamp.end_streak[2], float(lamp.segments)},
            .lamp = {lamp.color[0], lamp.color[1], lamp.color[2], lamp.range},
            .end_lamp = {lamp.end_color[0], lamp.end_color[1], lamp.end_color[2], 0.0f},
            .around = {},
            .tubes = {used, s32(tubes.size()), lamp.shape == Photo::Lamp::Ball ? 0 : 1,
                      lamp.lights == Photo::Lamp::Track ? 1 : 0},
        };
        const s32 first = used;
        Photo::Vec3 middle{};
        for (const auto& tube : tubes) {
            const auto from = rest.ToView(tube.from), to = rest.ToView(tube.to);
            constants.tubes[used++] = {{from[0], from[1], from[2], tube.radius}, {to[0], to[1], to[2], 0.0f}};
            middle = Photo::Plus(Photo::Plus(middle, from, 0.5f / float(tubes.size())), to, 0.5f / float(tubes.size()));
        }
        float radius = 0;
        for (s32 i = first; i < used; ++i) {
            for (const auto& end : {constants.tubes[i].from, constants.tubes[i].to}) {
                radius = std::max(radius, Photo::Length(Photo::Plus({end[0], end[1], end[2]}, middle, -1.0f)));
            }
        }
        constants.streaks[constants.count - 1].around = {middle[0], middle[1], middle[2], radius + lamp.size * 0.5f};
    }
    if (constants.count == 0) {
        return;
    }
    const std::array axes{camera.right, camera.up, camera.forward};
    for (int i = 0; i < 3; ++i) {
        constants.axes[i] = {axes[i][0], axes[i][1], axes[i][2], 0.0f};
    }
    constants.view_scale = {1.0f / camera.scale_x, 1.0f / camera.scale_y};
    constants.depth_param = {camera.depth_scale, camera.depth_offset};
    constants.size = {s32(width), s32(height)};
    constants.brightest = brightest;
    constants.sharp = sharp;
    Prepare();

    // What the lamps wrote is read.
    for (auto* image : {&color, distance}) {
        if (image) {
            runtime.Transit(image, vk::ImageLayout::eGeneral, vk::PipelineStageFlagBits2::eComputeShader,
                            vk::AccessFlagBits2::eShaderRead | vk::AccessFlagBits2::eShaderWrite);
        }
    }
    runtime.FlushBarriers();
    auto& stream = buffer_cache.GetStreamBuffer();
    const u64 offset = stream.Copy(&constants, sizeof(constants), instance.UniformMinAlignment());
    if (auto* profiler = GpuProfiler::Get()) {
        profiler->Mark(0x7068'6f74'6f03ull, [] { return "photo mode: streaks"; });
    }
    // Runs on the recording thread, so it owns all it uses.
    scheduler.Record([=, uniforms = stream.Handle(), layout = *pass.layout,
                      pipeline = pass.For(views.samples)](vk::CommandBuffer cmdbuf) {
        PhotoCompute::Run(cmdbuf, layout, pipeline,
                          {PhotoCompute::Sampled(views.depth), PhotoCompute::Storage(views.color),
                           {vk::DescriptorType::eUniformBuffer, {}, {uniforms, offset, sizeof(Constants)}},
                           PhotoCompute::Sampled(views.material), PhotoCompute::Storage(views.distance)},
                          {}, width, height);
    });
}

} // namespace Vulkan
