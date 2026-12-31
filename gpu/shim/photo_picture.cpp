// SPDX-License-Identifier: GPL-2.0-or-later
#include "photo_game.h"
#include "photo_page.h"
#include "photo_picture.h"

#include <atomic>

namespace PhotoPicture {
namespace {

std::atomic<bool> restart{false}, wants_hold{false};
bool held = false, reset = false; ///< `reset`: the settings, since photo mode was opened

} // namespace

void OnFrame() {
    const auto roll = PhotoPage::TakeRoll();
    bool start = restart.exchange(false);
    if (!runtime_wipeout_paused() || !runtime_wipeout_photo_open()) {
        held = reset = false;
        return;
    }
    reset = reset || runtime_wipeout_reset_photo_settings() != 0;
    if (roll) {
        runtime_wipeout_set_photo_roll(float(*roll));
        start = true;
    }
    const bool hold = wants_hold;
    if (hold) {
        runtime_wipeout_show_live(); // every frame
    } else if (start || held) {
        runtime_wipeout_restart_photo();
    }
    held = hold;
}

void Restart() {
    restart = true;
}
bool Restarting() {
    return restart;
}
void Hold(bool hold) {
    wants_hold = hold;
}

} // namespace PhotoPicture
