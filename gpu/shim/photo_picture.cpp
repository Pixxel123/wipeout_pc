// SPDX-License-Identifier: GPL-2.0-or-later
#include "photo_game.h"
#include "photo_picture.h"

#include <atomic>

namespace PhotoPicture {
namespace {

std::atomic<bool> wants_hold{false};
bool held = false, reset = false; ///< `reset`: the settings, since photo mode was opened

} // namespace

void OnFrame() {
    const bool photo = runtime_wipeout_paused() != 0 && runtime_wipeout_photo_open() != 0;
    if (!photo) {
        held = reset = false;
        return;
    }
    reset = reset || runtime_wipeout_reset_photo_settings() != 0;
    const bool hold = wants_hold;
    if (hold) {
        runtime_wipeout_show_live(); // every frame
    } else if (held) {
        runtime_wipeout_restart_photo();
    }
    held = hold;
}

void Hold(bool hold) {
    wants_hold = hold;
}

} // namespace PhotoPicture
