// SPDX-License-Identifier: GPL-2.0-or-later
#include "video_core/renderer_vulkan/vk_photo_light.h"

#include <algorithm>
#include <cmath>
#include <array>
#include <chrono>
#include <cstdio>
#include <utility>

#include <fmt/format.h>

#include "photo_game.h"
#include "photo_page.h"
#include "photo_picture.h"
#include "photo_rewind.h"
#include "video_core/buffer_cache/buffer_cache.h"
#include "video_core/host_shaders/photo_light_comp.h"
#include "video_core/host_shaders/photo_light_ms_comp.h"
#include "video_core/renderer_vulkan/vk_gpu_profiler.h"
#include "video_core/renderer_vulkan/vk_instance.h"
#include "video_core/renderer_vulkan/vk_runtime.h"
#include "video_core/renderer_vulkan/vk_scheduler.h"
#include "video_core/texture_cache/texture_cache.h"

namespace Vulkan {

namespace {

/// The uniform buffer of photo_light.comp.
struct Constants {
    using Vec4 = std::array<float, 4>;
    struct Lamp {
        Vec4 position;                     ///< from the camera, in the world's axes; w: range
        Vec4 color;                        ///< w: shine
        std::array<float, 2> shadow_param; ///< of its map; 0: casts none
        s32 lights;
        float inner;                       ///< cosine at which the beam starts to fade
        Vec4 direction;                    ///< of the beam; w: the cosine at which it ends
        Vec4 half_width;                   ///< of a panel or ring; w: 1 a panel, 2 a ring
        Vec4 half_height;                  ///< w: 1 light paint
        Vec4 middle;                       ///< of all of it, as position; w: a ball's radius
    };
    std::array<Lamp, Photo::MaxLamps> lamps;
    std::array<Vec4, 3> axes; ///< the camera's right, up and forward in the world
    std::array<float, 2> view_scale;
    std::array<float, 2> depth_param;
    std::array<s32, 2> size;
    s32 count;
    float scene;
    float brightest;
    s32 map_apart; ///< the lamp with shadows that has it, or -1
    s32 moved, others;
};
static_assert(sizeof(Constants) == 112 * Photo::MaxLamps + 96);

/// Their light, and what of it a hull mirrors.
constexpr vk::ImageSubresourceRange OthersLayers{vk::ImageAspectFlagBits::eColor, 0, 1, 0, 2};

} // namespace

PhotoLight::PhotoLight(const Instance& instance_, Scheduler& scheduler_,
                       VideoCore::TextureCache& texture_cache_,
                       VideoCore::BufferCache& buffer_cache_, Runtime& runtime_)
    : instance{instance_}, scheduler{scheduler_}, texture_cache{texture_cache_},
      buffer_cache{buffer_cache_}, runtime{runtime_},
      shadow{instance_, scheduler_, buffer_cache_, runtime_}, material{instance_, scheduler_},
      streak{instance_, scheduler_, buffer_cache_, runtime_}, bokeh{instance_, scheduler_, runtime_} {}

PhotoLight::~PhotoLight() = default;

float PhotoLight::Brightest() {
    float values[5];
    int choices[4];
    const float exposure = runtime_wipeout_photo_settings(values, choices) ? values[4] : 1.0f;
    return 1.6f / std::max(exposure, 0.1f);
}

bool PhotoLight::WantsCasters() const noexcept {
    return shown.CastsShadows() || PhotoPage::ShowsLights();
}

bool PhotoLight::WantsMaterials() const noexcept {
    return shown.count > 0 || PhotoPage::ShowsLights();
}

void PhotoLight::CreatePipelines() {
    using enum vk::DescriptorType;
    static constexpr std::array Types{eSampledImage, eStorageImage, eCombinedImageSampler, eSampledImage, eUniformBuffer,
                                      eStorageImage, eCombinedImageSampler, eStorageImage};
    pass.Create(instance.GetDevice(), Types, 0, PHOTO_LIGHT_COMP, PHOTO_LIGHT_MS_COMP);
}

void PhotoLight::Report(std::string state) {
    if (state != reported) {
        reported = std::move(state);
        std::printf("Photo light: %s\n", reported.c_str());
    }
}

void PhotoLight::Prepare(bool lamps) {
    if (!passes.valid()) {
        passes = std::async(std::launch::async, [this] {
            CreatePipelines();
            streak.Prepare();
            bokeh.Prepare();
        });
    }
    if (lamps) {
        shadow.Prepare();
    }
}

void PhotoLight::Close() {
    shadow.Release();
    material.Release();
    bokeh.Release();
    ReleaseOthers();
    rest_camera.reset();
    shown = {};
}

void PhotoLight::OnFrame(u32 surfaces, u32 pending, bool blends) {
    // The picture's first frames were lit without some surfaces: take it again.
    const bool all_known = surfaces > 0 && pending == 0;
    if (all_known && !surfaces_known && !PhotoPicture::Moving() && !preview) {
        PictureStarted();
        PhotoPicture::Restart();
    }
    surfaces_known = all_known;
    PhotoPicture::Hold(preview && !winds && blends);
    material.OnFrame();
    shadow.Clear();
}

bool PhotoLight::Moving(const Photo::Camera& camera, int frame, int all, bool changed, bool takes_photo) {
    using namespace std::chrono_literals;
    const auto now = std::chrono::steady_clock::now();
    if (all == 1) { // every frame is a whole picture, as those of a move are
        last_move = now;
        rest = 250ms;
        finished_frames = 0;
        return preview = true;
    }
    if (PhotoPicture::Moving()) { // it starts the picture again itself
        winds = preview = true;
        finished_frames = 0;
        last_camera = camera;
        return true;
    }
    if (std::exchange(winds, false)) {
        preview = false;
        settled = now;
    }
    // While a lamp or the camera moves, and for a rest after it, the game is to show its frames as
    // they are (PhotoPicture::Hold), and starts its picture again once that ends, with all of the
    // photo's frames in full quality.
    const bool finished = frame > 0 && frame >= all;
    // While it blends, the game moves the camera through the shutter time: outside such a rest only
    // the cameras of a picture that has been full for a few frames are compared.
    full_frames = finished ? full_frames + 1 : 0;
    const bool compares = preview ? now - preview_since > 100ms : full_frames > 5;
    const bool turned = compares && !camera.IsNear(last_camera);
    // By the game, for a setting. The restart below is no move; the game needs a few frames to show it.
    const bool restarted = !preview && frame < last_frame && frame < all && now - settled > 250ms;
    last_frame = frame;
    last_camera = camera;
    if (takes_photo) {
        preview = false; // it starts its pictures itself
    } else if (changed || turned || restarted) {
        if (!std::exchange(preview, true)) {
            preview_since = now;
        }
        last_move = now;
        rest = restarted ? 250ms : 2000ms; // what a setting does is to be seen soon
    }
    if (preview && now - last_move > rest) {
        preview = false;
        settled = now;
    }
    // The game keeps a finished picture. It is ahead of this thread, so a few frames that still
    // belong to the picture follow after its count is full.
    finished_frames = finished && !preview ? finished_frames + 1 : 0;
    return preview;
}

PhotoLight::Others PhotoLight::OthersIn(const Photo::Camera& camera, bool moving) {
    for (int n = 0; n < shown.count; ++n) {
        if (n != moved_lamp && shown.lamps[n] != others_shown.lamps[n]) {
            moved_lamp = n;
            still_frames = 0;
        }
    }
    others_shown.lamps[moved_lamp] = shown.lamps[moved_lamp];
    const bool still = moving && shown == others_shown && camera == others_camera && surfaces_known && moved_casters == 0;
    others_shown = shown;
    others_camera = camera;
    still_frames = still ? still_frames + 1 : 0;
    // The game is a few frames ahead: the scene can still change after its settings.
    constexpr int Settled = 5;
    // One more lamp takes about as long as reading the image.
    return still_frames < Settled || shown.count < 3 ? Others::Unused
           : still_frames == Settled                 ? Others::Written
                                                     : Others::Read;
}

void PhotoLight::CreateOthers(u32 width, u32 height) {
    ReleaseOthers();
    const auto device = instance.GetDevice();
    constexpr auto Format = vk::Format::eR16G16B16A16Sfloat;
    others_image = VideoCore::UniqueImage(device, instance.GetAllocator());
    others_image.Create(vk::ImageCreateInfo{
        .imageType = vk::ImageType::e2D,
        .format = Format,
        .extent = {width, height, 1},
        .mipLevels = 1,
        .arrayLayers = OthersLayers.layerCount,
        .samples = vk::SampleCountFlagBits::e1,
        .tiling = vk::ImageTiling::eOptimal,
        .usage = vk::ImageUsageFlagBits::eStorage,
        .initialLayout = vk::ImageLayout::eUndefined,
    });
    others_view = Check(device.createImageViewUnique({
        .image = vk::Image(others_image),
        .viewType = vk::ImageViewType::e2DArray,
        .format = Format,
        .subresourceRange = OthersLayers,
    }));
    others_size = {width, height};
}

void PhotoLight::ReleaseOthers() {
    still_frames = 0;
    if (others_image) {
        // The GPU may still use them.
        scheduler.DeferOperation([old = std::move(others_image), old_view = std::move(others_view)] {});
    }
}

void PhotoLight::Apply(const Scene& scene, bool takes_photo) {
    const auto& camera = scene.camera;
    if (!scene.color || !scene.depth || !camera) {
        Report(!scene.color || !scene.depth ? "off, no scene pass" : "off, no camera");
        return;
    }
    const auto wanted = PhotoPage::Lighting();
    // The past that is shown moves as a lamp does.
    const int back = PhotoRewind::Shown();
    const bool wound = back != std::exchange(shown_back, back);
    const bool changed = wanted != shown || wound;
    if (wound) {
        moved_casters = 4; // the game is a few frames ahead of this thread
    }
    if (wanted != shown) {
        shown = wanted;
        if (!shown.Changes()) {
            PhotoPicture::Restart();
            restart_in = 4; // the game is a few frames ahead: this picture can have one from before
        }
    }
    if (restart_in > 0 && --restart_in == 0 && !shown.Changes() && !takes_photo) {
        PhotoPicture::Restart();
    }
    if (!shown.Changes()) {
        preview = false;
        Report("off, no lamp");
        return;
    }
    int all = 0;
    const int frame = runtime_wipeout_photo_frames(&all);
    const bool moves = Moving(*camera, frame, all, changed, takes_photo);
    if (moves || full_frames > 5 || !rest_camera) {
        rest_camera = *camera;
    }
    // What is drawn after a picture is finished is not seen, but the game sets its exposure by it, and
    // the next picture starts with that: the lamps stay lit, as simply as in a move.
    const bool moving = moves || finished_frames > 4;
    auto& color = texture_cache.GetImage(scene.color);
    auto& depth = texture_cache.GetImage(scene.depth);
    const u32 width = color.info.size.width, height = color.info.size.height;
    if (color.info.pixel_format != vk::Format::eB10G11R11UfloatPack32 ||
        depth.info.pixel_format != vk::Format::eD32Sfloat || depth.info.size.width != width ||
        depth.info.size.height != height ||
        !(color.usage_flags & vk::ImageUsageFlagBits::eStorage)) {
        Report(fmt::format("off, scene {} {}x{} and depth {} {}x{} are not usable",
                           vk::to_string(color.info.pixel_format), width, height,
                           vk::to_string(depth.info.pixel_format), depth.info.size.width,
                           depth.info.size.height));
        return;
    }
    // Without it a streak has the blur of what is behind it.
    auto* distance = scene.distance ? &texture_cache.GetImage(scene.distance) : nullptr;
    if (distance && (distance->info.pixel_format != vk::Format::eR16G16Sfloat ||
                     distance->info.size.width != width || distance->info.size.height != height ||
                     !(distance->usage_flags & vk::ImageUsageFlagBits::eStorage))) {
        distance = nullptr;
    }
    Prepare(false); // a lamp in the frame photo mode opened
    passes.wait();
    if (!others_image || others_size != std::array{width, height}) {
        CreateOthers(width, height);
    }
    const Others others = OthersIn(*camera, moving);
    Constants constants{
        .axes = {},
        .view_scale = {1.0f / camera->scale_x, 1.0f / camera->scale_y},
        .depth_param = {camera->depth_scale, camera->depth_offset},
        .size = {s32(width), s32(height)},
        .count = shown.count,
        .scene = shown.SceneLevel(),
        .brightest = Brightest(),
        .map_apart = -1,
        .moved = moved_lamp,
        .others = s32(others),
    };
    const std::array axes{camera->right, camera->up, camera->forward};
    for (int i = 0; i < 3; ++i) {
        constants.axes[i] = {axes[i][0], axes[i][1], axes[i][2], 0.0f};
    }
    std::vector<PhotoShadow::Source> views; ///< of the lamps with shadows, as photo_light.comp counts them
    for (int n = 0; n < shown.count; ++n) {
        // Light paint shows where its lamp stands while something moves.
        const Photo::Lamp lamp =
            moving ? shown.lamps[n]
                   : Photo::TakenAlong(Photo::OnPath(shown.lamps[n], frame, all), *rest_camera, *camera);
        auto position = lamp.position;
        auto& out = constants.lamps[n];
        // The frames of a picture at rest make up the lamp's shape. One that moves has a single frame.
        const auto inside = moving ? Photo::Vec3{} : Photo::OnLamp(lamp, frame);
        const auto color = Photo::ColorOf(lamp, inside);
        out.half_width[3] = float(lamp.shape);
        out.half_height[3] = lamp.paints ? 1.0f : 0.0f;
        for (int i = 0; i < 3; ++i) {
            out.half_width[i] = lamp.half_width[i];
            out.half_height[i] = lamp.half_height[i];
            out.middle[i] = position[i] - camera->position[i];
            position[i] += inside[i];
            out.position[i] = position[i] - camera->position[i];
            out.color[i] = color[i];
        }
        out.position[3] = lamp.range;
        out.middle[3] = lamp.size;
        out.color[3] = lamp.shine;
        out.lights = lamp.lights;
        out.inner = lamp.inner;
        out.direction = {lamp.direction[0], lamp.direction[1], lamp.direction[2], lamp.outer};
        if (lamp.shadows) {
            out.shadow_param = PhotoShadow::DepthParam(lamp.range);
            views.push_back({.position = position, .range = lamp.range, .frame = moving ? 0 : frame});
        }
    }
    if (moved_casters > 0) {
        --moved_casters;
        shadow.Forget();
    }
    shadow.Render(views);
    constants.map_apart = shadow.Apart();
    // The scene's samples become one a pixel here, as they do when the game's next pass reads it.
    runtime.SetBackingSamples(&color, 1);
    if (distance) {
        runtime.SetBackingSamples(distance, 1);
    }
    const u32 depth_samples = depth.backing->num_samples;
    const auto device = instance.GetDevice();
    const vk::ImageView depth_view = PhotoCompute::View(device, depth, vk::ImageAspectFlagBits::eDepth);
    const vk::ImageView color_view = PhotoCompute::View(device, color, vk::ImageAspectFlagBits::eColor);
    const vk::ImageView distance_view =
        distance ? PhotoCompute::View(device, *distance, vk::ImageAspectFlagBits::eColor) : vk::ImageView{};

    scheduler.EndRendering();
    runtime.Transit(&depth, vk::ImageLayout::eShaderReadOnlyOptimal,
                    vk::PipelineStageFlagBits2::eComputeShader, vk::AccessFlagBits2::eShaderRead);
    for (auto* image : {&color, distance}) {
        if (image) {
            runtime.Transit(image, vk::ImageLayout::eGeneral, vk::PipelineStageFlagBits2::eComputeShader,
                            vk::AccessFlagBits2::eShaderRead | vk::AccessFlagBits2::eShaderWrite);
        }
    }
    runtime.FlushBarriers();
    const vk::ImageView material_view = material.PrepareRead(width, height, depth_samples);

    auto& stream = buffer_cache.GetStreamBuffer();
    const u64 offset = stream.Copy(&constants, sizeof(constants), instance.UniformMinAlignment());
    if (auto* profiler = GpuProfiler::Get()) {
        profiler->Mark(0x7068'6f74'6f02ull, [] { return "photo mode: lamps"; });
    }
    // Runs on the recording thread, so it owns all it uses.
    scheduler.Record([=, uniforms = stream.Handle(), maps = shadow.Maps(), apart = shadow.MapApart(), layout = *pass.layout,
                      pipeline = pass.For(depth_samples), image = vk::Image(others_image),
                      others_all = *others_view](vk::CommandBuffer cmdbuf) {
        if (others != Others::Unused) {
            const bool is_new = others == Others::Written;
            const vk::ImageMemoryBarrier2 wait{
                .srcStageMask = vk::PipelineStageFlagBits2::eComputeShader,
                .srcAccessMask = is_new ? vk::AccessFlagBits2::eNone : vk::AccessFlagBits2::eShaderWrite,
                .dstStageMask = vk::PipelineStageFlagBits2::eComputeShader,
                .dstAccessMask = is_new ? vk::AccessFlagBits2::eShaderWrite : vk::AccessFlagBits2::eShaderRead,
                .oldLayout = is_new ? vk::ImageLayout::eUndefined : vk::ImageLayout::eGeneral,
                .newLayout = vk::ImageLayout::eGeneral,
                .image = image,
                .subresourceRange = OthersLayers,
            };
            cmdbuf.pipelineBarrier2({.imageMemoryBarrierCount = 1, .pImageMemoryBarriers = &wait});
        }
        PhotoCompute::Run(cmdbuf, layout, pipeline,
                          {PhotoCompute::Sampled(depth_view), PhotoCompute::Storage(color_view),
                           {vk::DescriptorType::eCombinedImageSampler, maps}, PhotoCompute::Sampled(material_view),
                           {vk::DescriptorType::eUniformBuffer, {}, {uniforms, offset, sizeof(Constants)}},
                           PhotoCompute::Storage(distance_view), {vk::DescriptorType::eCombinedImageSampler, apart},
                           PhotoCompute::Storage(others_all)},
                          {}, width, height);
    });
    streak.Render(color, distance, {color_view, depth_view, material_view, distance_view, depth_samples},
                  *camera, *rest_camera, shown, constants.brightest, scene.blur.Sharp());
    if (distance && scene.blur.strength > 0.0f) {
        const float turn = moving ? 0.0f : std::fmod(float(frame) * 0.618034f, 1.0f);
        bokeh.Render(color, *distance, color_view, distance_view, scene.blur, constants.brightest, turn);
    }
    Report("on");
    scheduler.DeferOperation([device, depth_view, color_view, distance_view] {
        device.destroyImageView(depth_view);
        device.destroyImageView(color_view);
        device.destroyImageView(distance_view);
    });
}

} // namespace Vulkan
