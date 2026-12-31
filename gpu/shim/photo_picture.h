// SPDX-License-Identifier: GPL-2.0-or-later
// wipeout: the picture the game blends from many frames in photo mode, on the game's own thread.
#pragma once

namespace PhotoPicture {

/// The game's thread, at the end of each of its frames: its settings are those of the first time
/// whenever photo mode is opened, and the camera gets the page's roll.
void OnFrame();

} // namespace PhotoPicture
