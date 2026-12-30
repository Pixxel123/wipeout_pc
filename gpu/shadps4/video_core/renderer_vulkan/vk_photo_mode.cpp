// SPDX-License-Identifier: GPL-2.0-or-later
#include "video_core/renderer_vulkan/vk_photo_mode.h"

#include <cstdio>

#include "photo_game.h"
#include "photo_page.h"

namespace Vulkan {

bool PhotoMode::Enabled() noexcept {
    // Not in the constructor: the game may not be loaded then.
    int all = 0;
    return known || (known = runtime_wipeout_photo_frames(&all) >= 0);
}

void PhotoMode::OnFrame(bool paused) {
    const bool was_active = mode.Active();
    mode.OnFrame(paused, runtime_wipeout_photo_open() != 0);
    if (mode.Active() != was_active) {
        std::printf("Photo mode: %s\n", mode.Active() ? "open" : "closed");
        PhotoPage::Clear();
    }
    PhotoPage::SetScene(mode.Shown(), camera);
    if (const auto roll = PhotoPage::TakeRoll(); roll && mode.Shown()) {
        runtime_wipeout_set_photo_roll(float(*roll));
        runtime_wipeout_restart_photo();
    }
    scene_depth = {};
    camera.reset();
}

} // namespace Vulkan
