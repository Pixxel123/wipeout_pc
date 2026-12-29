// SPDX-License-Identifier: GPL-2.0-or-later
#include "video_core/renderer_vulkan/vk_photo_mode.h"

#include <cstdio>

#include "photo_page.h"
#include "photo_picture.h"
#include "video_core/renderer_vulkan/vk_scheduler.h"
#include "video_core/texture_cache/texture_cache.h"

extern "C" int runtime_wipeout_photo_open(void);
extern "C" void runtime_wipeout_restart_photo(void);
extern "C" void runtime_wipeout_set_photo_roll(float degrees);
extern "C" int runtime_wipeout_photo_frames(int* all);
namespace Vulkan {

PhotoMode::PhotoMode(const Instance& instance, Scheduler& scheduler,
                     VideoCore::TextureCache& texture_cache_, VideoCore::BufferCache& buffer_cache,
                     Runtime& runtime)
    : texture_cache{texture_cache_}, light{instance, scheduler, texture_cache_, buffer_cache, runtime},
      depth{instance, scheduler, runtime} {}

bool PhotoMode::Enabled() noexcept {
    // Not in the constructor: the game may not be loaded then.
    int all = 0;
    return known || (known = runtime_wipeout_photo_frames(&all) >= 0);
}

void PhotoMode::OnFinishedScene() {
    if (PhotoPage::ShowsLights() && !shot.Active() && scene.depth && scene.camera) {
        depth.Read(texture_cache.GetImage(scene.depth), *scene.camera);
    }
    light.Apply(scene, shot.Active());
}

void PhotoMode::OnFrame(bool paused, u32 surfaces, u32 pending) {
    const bool was_active = mode.Active();
    mode.OnFrame(paused, runtime_wipeout_photo_open() != 0);
    if (mode.Active() != was_active) {
        std::printf("Photo mode: %s\n", mode.Active() ? "open" : "closed");
        PhotoPage::Clear();
        if (was_active) {
            light.Close();
        }
    }
    PhotoPage::SetScene(mode.Shown(), scene.camera);
    if (mode.Active() && PhotoPage::ShowsLights()) {
        light.Prepare();
    }
    if (const auto roll = PhotoPage::TakeRoll(); roll && mode.Shown()) {
        runtime_wipeout_set_photo_roll(float(*roll));
        runtime_wipeout_restart_photo();
    }
    TakePhoto();
    light.OnFrame(surfaces, pending, mode.Shown() && !shot.Active());
    scene = {};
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
        runtime_wipeout_restart_photo();
    }
    ShowShot();
    if (shot.Active() && PhotoPicture::Moving()) {
        PhotoPicture::Settle(); // the shot starts its pictures itself, from the next frame on
        return;
    }
    int all = 0;
    const int frame = runtime_wipeout_photo_frames(&all);
    const bool taking = shot.Active();
    PhotoPage::SetPhotoProgress(shot.Progress(all));
    switch (shot.OnFrame(frame > 0 && frame >= all, Photo::wanted_part.load() < 0)) {
    case Photo::Shot::Step::Restart:
        light.PictureStarted();
        runtime_wipeout_restart_photo();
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
