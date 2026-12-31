// SPDX-License-Identifier: GPL-2.0-or-later
#include "photo_game.h"
#include "photo_page.h"
#include "photo_picture.h"

#include <atomic>
#include <chrono>

namespace PhotoPicture {
namespace {

using Clock = std::chrono::steady_clock;

/// This long after the last move the picture is blended again, with its motion blur.
constexpr std::chrono::seconds Rest{1};
Clock::time_point last_move;
std::atomic<bool> restart{false}, moving{false}, wants_hold{false};
bool held = false, reset = false; ///< `reset`: the settings, since photo mode was opened

} // namespace

void OnFrame() {
    const auto roll = PhotoPage::TakeRoll();
    bool start = restart.exchange(false);
    if (!runtime_wipeout_paused() || !runtime_wipeout_photo_open()) {
        moving = held = reset = false;
        runtime_wipeout_set_photo_shutter(100);
        return;
    }
    reset = reset || runtime_wipeout_reset_photo_settings() != 0;
    runtime_wipeout_set_photo_shutter(PhotoPage::WantedShutter());
    if (roll) {
        runtime_wipeout_set_photo_roll(float(*roll));
        start = true;
    }
    if (moving && Clock::now() - last_move > Rest) {
        moving = false;
        start = true; // all of its frames in full quality
    }
    const bool hold = wants_hold;
    if (moving || hold) {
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
void Moved() {
    last_move = Clock::now();
    moving = true;
}
bool Moving() {
    return moving;
}
void Settle() {
    moving = false;
}
void Hold(bool hold) {
    wants_hold = hold;
}

} // namespace PhotoPicture
