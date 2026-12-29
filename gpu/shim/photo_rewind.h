// SPDX-License-Identifier: GPL-2.0-or-later
// wipeout: photo mode can go back through the last seconds of the race.
#pragma once

namespace PhotoRewind {

inline constexpr int StepsPerSecond = 30, MaxSteps = 5 * StepsPerSecond;

/// The game's thread, at the end of each of its frames: nothing of the race runs then.
void OnFrame();

/// Any thread. The steps there are to go back, and how far back the race is shown.
[[nodiscard]] int Steps();
[[nodiscard]] int Shown();
/// Any thread: how far back it is to be shown, 0 for the present. A frame later it is.
void Want(int back);
/// Any thread. Another moment was looked for just now: the photo shows single frames, and is started
/// again after a rest. Settle: now, by the caller.
[[nodiscard]] bool Moving();
void Settle();
/// Any thread: the photo is to show single frames until this is false again, for the lamps and the
/// camera beside them. It is started again then. The game's thread does it: the game starts its
/// picture by itself when its camera stands still.
void Hold(bool hold);

} // namespace PhotoRewind
