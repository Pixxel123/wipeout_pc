// SPDX-License-Identifier: GPL-2.0-or-later
// wipeout: the picture the game blends from many frames in photo mode. While something moves in it,
// it is to show the single frames, and it is started again after a rest. The game's thread does it:
// the game starts its picture by itself when its camera stands still.
#pragma once

namespace PhotoPicture {

/// The game's thread, at the end of each of its frames.
void OnFrame();
/// The game's thread: another moment of the race is shown from now on.
void Moved();
/// Any thread. That was just now: single frames are shown. Settle: no longer, the caller starts the
/// picture again.
[[nodiscard]] bool Moving();
void Settle();
/// Any thread: single frames until this is false again, for the lamps and the camera beside them.
void Hold(bool hold);

/// Any thread: the game's thread is to start the picture again, as the game's own code writes there, too.
/// Restarting: it has not yet.
void Restart();
[[nodiscard]] bool Restarting();

} // namespace PhotoPicture
