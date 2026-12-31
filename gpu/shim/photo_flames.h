// SPDX-License-Identifier: GPL-2.0-or-later
// wipeout: the ships and their engines in the picture the game blends in photo mode. In its frames the
// game moves the ships and the camera back along their way, but not the flames and their light, which
// then show through the ships. They are moved like their ships for each frame, and put back after it.
// The ships and the camera part in bends when SHUTTER SPEED is over 100 %: they get the same way.
#pragma once

namespace PhotoFlames {

/// The game's thread, between two of its frames: before anything else looks at them, and after it.
void PutBack();
void Follow();

} // namespace PhotoFlames
