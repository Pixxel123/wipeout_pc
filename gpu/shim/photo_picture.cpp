// SPDX-License-Identifier: GPL-2.0-or-later
#include "photo_picture.h"

#include <atomic>
#include <chrono>

extern "C" int runtime_wipeout_paused(void);
extern "C" int runtime_wipeout_photo_open(void);
extern "C" int runtime_wipeout_reset_photo_settings(void);
extern "C" void runtime_wipeout_restart_photo(void);
extern "C" void runtime_wipeout_show_live(void);

namespace PhotoPicture {
namespace {

using Clock = std::chrono::steady_clock;

/// This long after the last move the picture is blended again, with its motion blur.
constexpr std::chrono::seconds Rest{2};
Clock::time_point last_move;
std::atomic<bool> moving{false}, wants_hold{false};
bool held = false, reset = false; ///< `reset`: the settings, since photo mode was opened

} // namespace

void OnFrame() {
    const bool photo = runtime_wipeout_paused() != 0 && runtime_wipeout_photo_open() != 0;
    if (!photo) {
        moving = held = reset = false;
        return;
    }
    reset = reset || runtime_wipeout_reset_photo_settings() != 0;
    if (moving && Clock::now() - last_move > Rest) {
        moving = false;
        runtime_wipeout_restart_photo(); // all of its frames in full quality
    }
    const bool hold = wants_hold;
    if (moving || hold) {
        runtime_wipeout_show_live(); // every frame
    } else if (held) {
        runtime_wipeout_restart_photo();
    }
    held = hold;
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
