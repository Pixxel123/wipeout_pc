// SPDX-License-Identifier: GPL-2.0-or-later
// wipeout: the page with three tabs in the game's photo mode (vk_photo_page.h) between the threads that
// use it: the pad gives it input, the GPU thread takes its lamps, the presenter draws it in
// place of the game's own list.
#pragma once

#include <optional>
#include <span>

#include "video_core/renderer_vulkan/vk_photo_camera.h"
#include "video_core/renderer_vulkan/vk_photo_lamps.h"

struct ImDrawList;
struct ImFont;

namespace PhotoPage {

/// GPU thread, once a frame: the camera of the last one.
void SetScene(const std::optional<Vulkan::Photo::Camera>& camera);
/// GPU thread: how far away the scene is, in rows of `width` that fill the picture. What is nearer than
/// the icon of a light hides it.
void SetDistances(std::span<const float> distances, int width);
/// GPU thread: the lamps in the world.
[[nodiscard]] Vulkan::Photo::Lighting Lighting();
/// The game's thread: the roll in degrees the page has just given the camera, once each.
[[nodiscard]] std::optional<int> TakeRoll();
/// Any thread: SHUTTER SPEED in percent, 100 for the game's own up to there.
[[nodiscard]] int WantedShutter();
/// GPU thread: whether the player wants a photo, once for each.
[[nodiscard]] bool TakePhoto();
/// GPU thread: one is being taken, the pad does nothing but cancel it with Circle.
void SetTakesPhoto(bool takes);
[[nodiscard]] bool CancelsPhoto();
/// GPU thread: how much of it is done, 0 to 1. The page shows only this meanwhile.
void SetPhotoProgress(float progress);
/// Any thread: what became of it. `text` is a literal.
void ShowPhotoNote(const char* text, int milliseconds);
/// GPU thread: the page is on its LIGHTING tab.
[[nodiscard]] bool ShowsLights();
/// GPU thread: what is in focus is to be shown.
[[nodiscard]] bool ShowsFocus();
/// GPU thread: the pause ended, the lamps go.
void Clear();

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
