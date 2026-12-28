// SPDX-License-Identifier: GPL-2.0-or-later
#include "photo_page.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <mutex>
#include <optional>
#include <span>
#include <string>

#include "imgui.h"
#include "video_core/renderer_vulkan/vk_photo_page.h"

using namespace Vulkan::Photo;

namespace {

std::mutex mutex;
Page page;                    // all under mutex
bool photo_open = false;
std::optional<Camera> camera; // the last one: a frame without a camera keeps it

struct Picture {
    float x = 0, y = 0, width = 0, height = 0;
} picture; // present thread

constexpr ImU32 White = IM_COL32(255, 255, 255, 255);
constexpr ImU32 Grey = IM_COL32(150, 150, 150, 255);
constexpr ImU32 Black = IM_COL32(0, 0, 0, 225);
constexpr ImU32 Red = IM_COL32(226, 0, 0, 255);

/// Draws in the 1280x720 the game lays its menus out in: the middle 16:9 of the picture.
struct Canvas {
    ImDrawList* draw;
    ImVec2 origin;
    float scale;

    [[nodiscard]] ImVec2 At(float x, float y) const {
        return {origin.x + x * scale, origin.y + y * scale};
    }
    void Box(float x0, float y0, float x1, float y1, ImU32 color) const {
        draw->AddRectFilled(At(x0, y0), At(x1, y1), color);
    }
    [[nodiscard]] float Width(const char* text, float size = 17.0f) const {
        return ImGui::GetFont()->CalcTextSizeA(size * scale, FLT_MAX, 0.0f, text).x / scale;
    }
    /// Twice, a little apart: the font has no bold, which the game's menus are in.
    void Text(float x, float y, ImU32 color, const char* text, float size = 17.0f) const {
        for (const float shift : {0.0f, 0.7f}) {
            draw->AddText(ImGui::GetFont(), size * scale, At(x + shift, y - size * 0.58f), color, text);
        }
    }
    void Arrows(float x, float y, ImU32 color) const {
        draw->AddTriangleFilled(At(x - 2, y - 6), At(x - 9, y), At(x - 2, y + 6), color);
        draw->AddTriangleFilled(At(x + 2, y - 6), At(x + 2, y + 6), At(x + 9, y), color);
    }
};

// Where the game's own list is.
constexpr float ListLeft = 31, Values = 384, ListRight = 569, FirstRow = 124, Pitch = 33.1f;

ImU32 Color(const Vec3& tint, int alpha = 255) {
    const auto part = [](float v) { return int(std::clamp(v, 0.0f, 1.0f) * 255.0f); };
    return IM_COL32(part(tint[0]), part(tint[1]), part(tint[2]), alpha);
}

struct Row {
    std::string name, value;
    float level = -1.0f; ///< 0 to 1: a bar
    bool arrows = true;
    std::optional<Vec3> tint;
};

void DrawRow(const Canvas& c, int line, const Row& row, bool selected) {
    const float y = FirstRow + Pitch * float(line);
    c.Box(ListLeft, y - 12, selected ? ListRight + 40 : ListRight, y + 12, selected ? Red : Black);
    c.Text(ListLeft + 25, y, White, row.name.c_str());
    if (row.arrows) {
        c.Arrows(Values - 25, y, White);
    }
    if (row.level >= 0.0f && !selected) {
        c.Box(Values + 60, y - 6, ListRight - 6, y + 6, IM_COL32(60, 60, 60, 255));
        c.Box(Values + 60, y - 6, Values + 60 + (ListRight - 66 - Values) * row.level, y + 6, White);
    } else if (row.level >= 0.0f) {
        c.Box(Values + 60, y - 6, ListRight - 6, y + 6, IM_COL32(120, 0, 0, 255));
        c.Box(Values + 60, y - 6, Values + 60 + (ListRight - 66 - Values) * row.level, y + 6, White);
    }
    c.Text(Values + 7, y, White, row.value.c_str());
    if (row.tint) {
        c.Box(ListRight + 8, y - 8, ListRight + 32, y + 8, Color(*row.tint));
    }
}

std::string Percent(int value) {
    return std::to_string(value) + "%";
}

void DrawTabs(const Canvas& c) {
    const bool lighting = page.CurrentTab() == Page::Tab::Lighting;
    c.Box(ListLeft, 70, ListRight + 40, 100, Black);
    c.Text(ListLeft + 25, 85, Grey, "L1");
    float x = ListLeft + 62;
    const auto tab = [&](const char* name, bool current) {
        const float width = c.Width(name) + 24;
        if (current) {
            c.Box(x, 72, x + width, 98, Red);
        }
        c.Text(x + 12, 85, current ? White : Grey, name);
        x += width + 8;
    };
    tab("PHOTO MODE", !lighting);
    tab("LIGHTING", lighting);
    c.Text(x + 6, 85, Grey, "R1");
}

void DrawList(const Canvas& c) {
    int line = 0;
    const auto row = [&](const Row& r) {
        DrawRow(c, line, r, page.Row() == line);
        ++line;
    };
    row({.name = "SHIP"});
    for (int i = 0; i < MaxLamps; ++i) {
        const auto& light = page.Slots()[i];
        if (light) {
            row({.name = "LIGHT " + std::to_string(i + 1),
                 .value = light->visible ? Percent(light->brightness) : "OFF",
                 .arrows = false,
                 .tint = light->Tint()});
        } else {
            row({.name = "EMPTY SLOT", .arrows = false});
        }
    }
    row({.name = "SCENE LIGHT", .value = Percent(page.Scene()), .level = float(page.Scene()) / 200.0f});
}

void DrawLight(const Canvas& c) {
    const Light& light = *page.Slots()[page.Slot()];
    c.Box(ListLeft, 70, ListRight + 40, 100, Black);
    c.Text(ListLeft + 25, 85, White, ("LIGHT " + std::to_string(page.Slot() + 1)).c_str());
    char text[32];
    int line = 0;
    const auto row = [&](const Row& r) {
        DrawRow(c, line, r, page.Row() == line);
        ++line;
    };
    row({.name = "VISIBILITY", .value = light.visible ? "ON" : "OFF"});
    row({.name = "BRIGHTNESS", .value = Percent(light.brightness), .level = float(light.brightness) / 100});
    std::snprintf(text, sizeof(text), "%d°", light.hue);
    row({.name = "HUE", .value = text, .level = float(light.hue) / 360, .tint = light.Tint()});
    row({.name = "SATURATION", .value = Percent(light.saturation), .level = float(light.saturation) / 100});
    row({.name = "RANGE", .value = std::to_string(light.range), .level = float(light.range) / 60});
    std::snprintf(text, sizeof(text), "%.1f", float(light.softness) / 10.0f);
    row({.name = "SOFTNESS", .value = text, .level = float(light.softness) / 20});
    row({.name = "SHADOWS", .value = light.shadows ? "ON" : "OFF"});
    row({.name = "LIGHTS",
         .value = light.lights == Lamp::Ships ? "SHIPS"
                  : light.lights == Lamp::Track ? "TRACK" : "EVERYTHING"});
}

/// The buttons, at the right edge above the game's own.
void DrawPrompts(const Canvas& c) {
    struct Prompt {
        const char *name, *button;
    };
    static constexpr Prompt list[] = {
        {"SELECT", "CROSS"}, {"DELETE LIGHT", "SQUARE"}, {"BACK", "CIRCLE"}};
    static constexpr Prompt light[] = {{"IN / OUT", "L2 R2"},       {"MOVE LIGHT", "L"},
                                       {"ROTATE CAMERA", "R"},      {"LIGHT / CAMERA", "R1"},
                                       {"SNAP TO CAMERA", "R3"},    {"RESTORE DEFAULT", "SQUARE"},
                                       {"BACK", "CIRCLE"}};
    static constexpr Prompt view[] = {{"TILT CAMERA", "L2 R2"}, {"ROTATE CAMERA", "L"},
                                      {"ZOOM CAMERA", "R"},     {"LIGHT / CAMERA", "R1"},
                                      {"SNAP TO CAMERA", "R3"}, {"RESTORE DEFAULT", "SQUARE"},
                                      {"BACK", "CIRCLE"}};
    const auto prompts = page.Slot() < 0      ? std::span<const Prompt>(list)
                         : page.MovesCamera() ? std::span<const Prompt>(view)
                                              : std::span<const Prompt>(light);
    float y = 645 - 27 * float(prompts.size());
    for (const auto& prompt : prompts) {
        c.Box(1000, y - 12, 1254, y + 12, IM_COL32(0, 0, 0, 150));
        c.Text(1160 - c.Width(prompt.name, 15), y, White, prompt.name, 15);
        c.Text(1174, y, Grey, prompt.button, 15);
        y += 27;
    }
}

/// A lamp in the scene, in its colour: over everything, so one inside a wall is found.
void DrawMarker(ImDrawList* draw, const Light& light, int number, bool current, float unit) {
    if (!camera) {
        return;
    }
    const Vec3 view = camera->ToView(light.position);
    const ImVec2 middle{picture.x + picture.width * 0.5f, picture.y + picture.height * 0.5f};
    const float depth = std::max(std::abs(view[2]), 0.05f);
    ImVec2 at{view[0] * camera->scale_x / depth, view[1] * camera->scale_y / depth};
    const float past = std::max(std::abs(at.x), std::abs(at.y));
    const bool inside = view[2] > 0.05f && past <= 1.0f;
    if (!inside) {
        // At the edge, on the side the lamp is.
        const float to_edge = 0.96f / std::max(past, 1e-3f);
        at = {at.x * to_edge, at.y * to_edge};
    }
    const ImVec2 p{middle.x + at.x * picture.width * 0.5f, middle.y - at.y * picture.height * 0.5f};
    const ImU32 color = Color(light.Tint(), light.visible ? 255 : 110);
    const ImU32 shade = IM_COL32(0, 0, 0, 160);
    const float r = (current ? 9.0f : 6.0f) * unit;
    const ImVec2 diamond[] = {{p.x, p.y - r * 1.4f}, {p.x + r, p.y}, {p.x, p.y + r * 1.4f}, {p.x - r, p.y}};
    if (inside && current) {
        // Its size in the scene: a metre around it.
        const float ring = std::clamp(camera->scale_y / view[2] * picture.height * 0.5f, 14 * unit,
                                      picture.height * 0.45f);
        draw->AddCircle(p, ring, shade, 0, 3.5f * unit);
        draw->AddCircle(p, ring, color, 0, 1.5f * unit);
    }
    draw->AddConvexPolyFilled(diamond, 4, color);
    draw->AddPolyline(diamond, 4, shade, ImDrawFlags_Closed, 1.5f * unit);
    const std::string name = std::to_string(number);
    draw->AddText(ImGui::GetFont(), 14 * unit, {p.x + r + 5 * unit, p.y - 9 * unit}, shade, name.c_str());
    draw->AddText(ImGui::GetFont(), 14 * unit, {p.x + r + 4 * unit, p.y - 10 * unit}, White, name.c_str());
}

} // namespace

namespace PhotoPage {

void SetScene(bool photo, const std::optional<Camera>& now) {
    std::scoped_lock lock{mutex};
    photo_open = photo;
    if (now) {
        camera = now;
    }
}

Vulkan::Photo::Lighting Lighting() {
    std::scoped_lock lock{mutex};
    return page.ToLighting();
}

void Clear() {
    std::scoped_lock lock{mutex};
    camera.reset();
    page.Clear();
}

void SetPicture(float x, float y, float width, float height) {
    picture = {x, y, width, height};
}

bool Visible() {
    std::scoped_lock lock{mutex};
    return page.Open();
}

void Draw(ImDrawList* draw) {
    std::scoped_lock lock{mutex};
    if (!page.Open() || picture.height <= 0.0f) {
        return;
    }
    const float scale = std::min(picture.width / 1280.0f, picture.height / 720.0f);
    const Canvas canvas{draw,
                        {picture.x + (picture.width - 1280.0f * scale) * 0.5f,
                         picture.y + (picture.height - 720.0f * scale) * 0.5f},
                        scale};
    if (page.Slot() < 0) {
        DrawTabs(canvas);
        if (page.CurrentTab() == Page::Tab::Game) {
            return; // the game's own list shows
        }
    }
    for (int i = 0; i < MaxLamps; ++i) {
        if (const auto& light = page.Slots()[i]) {
            const bool current = page.Slot() == i || (page.Slot() < 0 && page.Row() == Page::FirstSlot + i);
            DrawMarker(draw, *light, i + 1, current, scale);
        }
    }
    canvas.Box(ListLeft, 100, ListRight + 40, 374, IM_COL32(0, 0, 0, 255));
    if (page.Slot() < 0) {
        DrawList(canvas);
    } else {
        DrawLight(canvas);
    }
    DrawPrompts(canvas);
}

} // namespace PhotoPage

/// Pad thread, for every sample: `axes` left x, y, right x, y; `triggers` L2, R2.
extern "C" void gow3gpu_photo_page_input(uint32_t* buttons, uint8_t *axes, uint8_t *triggers,
                                         uint64_t time_us) {
    Pad pad{*buttons, axes[0], axes[1], axes[2], axes[3], triggers[0], triggers[1]};
    {
        std::scoped_lock lock{mutex};
        page.OnPad(pad, time_us, photo_open, camera);
    }
    *buttons = pad.buttons;
    axes[0] = pad.left_x;
    axes[1] = pad.left_y;
    axes[2] = pad.right_x;
    axes[3] = pad.right_y;
    triggers[0] = pad.l2;
    triggers[1] = pad.r2;
}
