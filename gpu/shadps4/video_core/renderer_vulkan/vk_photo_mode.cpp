// SPDX-License-Identifier: GPL-2.0-or-later
#include "video_core/renderer_vulkan/vk_photo_mode.h"

#include <cstdio>

#include "photo_game.h"
#include "photo_page.h"
#include "photo_picture.h"
#include "video_core/renderer_vulkan/vk_scheduler.h"
#include "video_core/texture_cache/texture_cache.h"

namespace Vulkan {

void PhotoMode::OnFrame() {
    const bool was_active = mode.Active();
    mode.OnFrame(runtime_wipeout_paused() != 0, runtime_wipeout_photo_open() != 0);
    if (mode.Active() != was_active) {
        std::printf("Photo mode: %s\n", mode.Active() ? "open" : "closed");
    }
    PhotoPage::SetScene(camera);
    TakePhoto();
    scene_depth = {};
    camera.reset();
}

std::array<float, 2> PhotoMode::Shift(VideoCore::ImageId depth) const {
    if (!shot.Active() || !depth || depth != scene_depth) {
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
    int all = 0;
    const int frame = runtime_wipeout_photo_frames(&all);
    const bool finished = !PhotoPicture::Restarting() && frame > 0 && frame >= all;
    const bool taking = shot.Active();
    PhotoPage::SetPhotoProgress(shot.Progress(all));
    switch (shot.OnFrame(finished, Photo::wanted_part.load() < 0)) {
    case Photo::Shot::Step::Restart:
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
