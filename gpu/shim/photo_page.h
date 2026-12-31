// SPDX-License-Identifier: GPL-2.0-or-later
// wipeout: the page in the game's photo mode (vk_photo_page.h) between the threads that use it: the pad
// gives it input, the GPU thread leaves out the game's own list, the presenter draws it in its place.
#pragma once

#include <optional>

struct ImDrawList;
struct ImFont;

namespace PhotoPage {

/// The game's thread: the roll in degrees the page has just given the camera, once each.
[[nodiscard]] std::optional<int> TakeRoll();

/// GPU thread: the game's own list and help are left out, the page is in their place.
[[nodiscard]] bool HidesMenu();

/// GPU thread: but the race HUD stays, as the photo has it.
[[nodiscard]] bool ShowsHud();

/// Present thread, once: the bold font.
void SetFont(ImFont* bold);
/// Present thread: where the game's picture is on the screen.
void SetPicture(float x, float y, float width, float height);
[[nodiscard]] bool Visible();
void Draw(ImDrawList* draw);

} // namespace PhotoPage
