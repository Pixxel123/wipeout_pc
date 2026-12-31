// SPDX-License-Identifier: GPL-2.0-or-later
#include "video_core/renderer_vulkan/vk_photo_mode.h"

#include <cstdio>
#include <utility>

#include "photo_game.h"
#include "photo_page.h"
#include "photo_picture.h"
#include "video_core/renderer_vulkan/vk_scheduler.h"
#include "video_core/texture_cache/texture_cache.h"

namespace Vulkan {

PhotoMode::PhotoMode(const Instance& instance, Scheduler& scheduler,
                     VideoCore::TextureCache& texture_cache_, VideoCore::BufferCache& buffer_cache,
                     Runtime& runtime)
    : texture_cache{texture_cache_}, light{instance, scheduler, texture_cache_, buffer_cache, runtime},
      depth{instance, scheduler, runtime}, guide{instance, scheduler, runtime},
      keep{instance, scheduler, runtime} {}

void PhotoMode::OnFinishedScene() {
    if (PhotoPage::ShowsLights() && !shot.Active() && scene.depth && scene.camera) {
        depth.Read(texture_cache.GetImage(scene.depth), *scene.camera);
    }
    light.Apply(scene, shot.Active());
    KeepShip();
    const bool guides = PhotoPage::ShowsFocus() && !shot.Active();
    if (std::exchange(guided, guides) != guides && !shot.Active()) {
        PhotoPicture::Restart();
    }
    if (guides && scene.color && scene.distance && scene.blur.strength > 0.0f) {
        guide.Render(texture_cache.GetImage(scene.color), texture_cache.GetImage(scene.distance), scene.blur,
                     PhotoLight::Brightest());
    }
}

void PhotoMode::KeepShip() {
    int all = 0;
    const int count = runtime_wipeout_photo_frames(&all);
    // Up to 100 % the picture is as the game makes it.
    const bool blends = PhotoPage::WantedShutter() > 100 && runtime_wipeout_photo_moment() > 0.0f;
    const auto step = keeping.OnScene(blends, count, all);
    Photo::Vec3 ship;
    if (step != Photo::Keeping::Step::None && scene.color && scene.distance && scene.depth && scene.camera &&
        runtime_wipeout_photo_ship_place(ship.data())) {
        keep.Render(texture_cache.GetImage(scene.color), texture_cache.GetImage(scene.distance),
                    texture_cache.GetImage(scene.depth), *scene.camera, ship, step == Photo::Keeping::Step::Start);
    }
}

void PhotoMode::OnFrame(u32 surfaces, u32 pending) {
    const bool was_active = mode.Active();
    mode.OnFrame(runtime_wipeout_paused() != 0, runtime_wipeout_photo_open() != 0);
    if (mode.Active() != was_active) {
        std::printf("Photo mode: %s\n", mode.Active() ? "open" : "closed");
        PhotoPage::Clear();
        if (was_active) {
            light.Close();
            keep.Release();
        }
    }
    PhotoPage::SetScene(scene.camera);
    if (mode.Active() && PhotoPage::ShowsLights()) {
        light.Prepare();
    }
    TakePhoto();
    light.OnFrame(surfaces, pending, mode.Shown() && !shot.Active());
    scene = {.blur = std::exchange(next_blur, {})};
}

std::array<float, 2> PhotoMode::Shift(VideoCore::ImageId depth) const {
    if (!shot.Active() || !depth || depth != scene.depth) {
        return {};
    }
    return Photo::ToScene(shot.Shift(), texture_cache.GetImage(depth).info.size.width);
}

void PhotoMode::StopShot() {
    if (shot.Active()) {
        shot.Stop();
        Photo::wanted_part = -1;
    }
}

void PhotoMode::ShowShot() {
    PhotoPage::SetTakesPhoto(shot.Active());
    Photo::whole_picture.store(shot.Active(), std::memory_order_relaxed);
}

void PhotoMode::TakePhoto() {
    if (PhotoPage::TakePhoto() && mode.Shown()) {
        shot.Start();
        (void)PhotoPage::CancelsPhoto(); // Circle of before
    } else if (!mode.Shown()) {
        StopShot();
    } else if (shot.Active() && PhotoPage::CancelsPhoto()) {
        StopShot();
        PhotoPage::ShowPhotoNote("NO PHOTO TAKEN", 2000);
        PhotoPicture::Restart();
    }
    ShowShot();
    if (shot.Active() && PhotoPicture::Moving()) {
        PhotoPicture::Settle(); // the shot starts its pictures itself, from the next frame on
        return;
    }
    int all = 0;
    const int frame = runtime_wipeout_photo_frames(&all);
    const bool finished = !PhotoPicture::Restarting() && frame > 0 && frame >= all;
    const bool taking = shot.Active();
    PhotoPage::SetPhotoProgress(shot.Progress(all));
    switch (shot.OnFrame(finished, Photo::wanted_part.load() < 0)) {
    case Photo::Shot::Step::Restart:
        light.PictureStarted();
        PhotoPicture::Restart();
        break;
    case Photo::Shot::Step::Capture:
        Photo::wanted_part = shot.Part();
        break;
    case Photo::Shot::Step::Failed:
        Photo::wanted_part = -1;
        PhotoPage::ShowPhotoNote("PHOTO FAILED", 3000);
        break;
    default:
        if (taking && !shot.Active()) {
            PhotoPage::ShowPhotoNote("SAVING PHOTO", 30000); // until it is saved
        }
        break;
    }
    ShowShot();
}

} // namespace Vulkan
