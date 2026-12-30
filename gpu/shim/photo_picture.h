// SPDX-License-Identifier: GPL-2.0-or-later
// wipeout: the picture the game blends from many frames in photo mode. While something moves in it,
// it is to show the single frames, and it is started again after a rest. The game's thread does it:
// the game starts its picture by itself when its camera stands still.
#pragma once

namespace PhotoPicture {

/// The game's thread, at the end of each of its frames.
void OnFrame();
/// Any thread: single frames until this is false again, for the lamps and the camera beside them.
void Hold(bool hold);

} // namespace PhotoPicture
