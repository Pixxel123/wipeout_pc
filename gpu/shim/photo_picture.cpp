// SPDX-License-Identifier: GPL-2.0-or-later
#include "photo_game.h"
#include "photo_page.h"
#include "photo_picture.h"

#include <atomic>

namespace PhotoPicture {
namespace {

std::atomic<bool> restart{false};

} // namespace

void OnFrame() {
    static bool reset = false; ///< since photo mode was opened
    const bool photo = runtime_wipeout_paused() != 0 && runtime_wipeout_photo_open() != 0;
    reset = photo && (reset || runtime_wipeout_reset_photo_settings() != 0);
    if (const auto roll = PhotoPage::TakeRoll(); roll && photo) {
        runtime_wipeout_set_photo_roll(float(*roll));
        restart = true;
    }
    if (restart.exchange(false) && photo) {
        runtime_wipeout_restart_photo();
    }
}

void Restart() {
    restart = true;
}
bool Restarting() {
    return restart;
}

} // namespace PhotoPicture
