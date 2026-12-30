// SPDX-License-Identifier: GPL-2.0-or-later
// wipeout: the picture the game blends from many frames in photo mode, on the game's own thread.
#pragma once

namespace PhotoPicture {

/// The game's thread, at the end of each of its frames: its settings are those of the first time
/// whenever photo mode is opened, and the camera gets the page's roll.
void OnFrame();

/// Any thread: the game's thread is to start the picture again, as the game's own code writes there, too.
/// Restarting: it has not yet.
void Restart();
[[nodiscard]] bool Restarting();

} // namespace PhotoPicture
