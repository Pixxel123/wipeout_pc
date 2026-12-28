// SPDX-License-Identifier: GPL-2.0-or-later
#include "photo_page.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <mutex>
#include <optional>
#include <span>
#include <string>
#include <utility>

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
ImFont* font = nullptr;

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
        return font->CalcTextSizeA(size * scale, FLT_MAX, 0.0f, text).x / scale;
    }
    /// `y`: the middle of its line.
    void Text(float x, float y, ImU32 color, const char* text, float size = 17.0f) const {
        draw->AddText(font, size * scale, At(x, y - size * 0.58f), color, text);
    }
    void Arrows(float x, float y, ImU32 color) const {
        draw->AddTriangleFilled(At(x - 2, y - 6), At(x - 9, y), At(x - 2, y + 6), color);
        draw->AddTriangleFilled(At(x + 2, y - 6), At(x + 2, y + 6), At(x + 9, y), color);
    }
};

// Where the game's own list is.
constexpr float ListLeft = 31, Values = 384, ListRight = 569, FirstRow = 124, Pitch = 33.1f;
constexpr int ListLines = 8;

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
    tab("PHOTO MODE", page.CurrentTab() == Page::Tab::Game);
    tab("CAMERA", page.CurrentTab() == Page::Tab::Camera);
    tab("LIGHTING", page.CurrentTab() == Page::Tab::Lighting);
    c.Text(x + 6, 85, Grey, "R1");
}

void DrawList(const Canvas& c) {
    int line = 0;
    const auto row = [&](const Row& r) {
        DrawRow(c, line, r, page.Row() == line);
        ++line;
    };
    for (int i = 0; i < MaxLamps; ++i) {
        const auto& light = page.Slots()[i];
        if (light) {
            row({.name = "LIGHT " + std::to_string(i + 1),
                 .value = !light->visible               ? "OFF"
                          : light->type == Light::Stage ? "STAGE LIGHT"
                                                        : "BULB",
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
    // Eight rows fit in the place of the game's list; the others follow as it scrolls.
    auto row = [&, index = 0, line = 0](const Row& r) mutable {
        const int current = index++;
        if (!Page::HasRow(light, current)) {
            return;
        }
        const int before = light.type == Light::Bulb && page.Row() > Page::OuterBeam ? 2 : 0;
        const int first = std::max(page.Row() - before - (ListLines - 1), 0);
        const int at = line++ - first;
        if (at >= 0 && at < ListLines) {
            DrawRow(c, at, r, page.Row() == current);
        }
    };
    row({.name = "TYPE", .value = light.type == Light::Stage ? "STAGE LIGHT" : "BULB"});
    row({.name = "VISIBILITY", .value = light.visible ? "ON" : "OFF"});
    row({.name = "BRIGHTNESS", .value = Percent(light.brightness), .level = float(light.brightness) / 100});
    for (const auto& [name, width] : {std::pair{"INNER BEAM", light.inner}, {"OUTER BEAM", light.outer}}) {
        std::snprintf(text, sizeof(text), "%d°", width);
        row({.name = name, .value = text, .level = float(width) / 140});
    }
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

/// A button of the pad around the middle `x`, `y`.
void DrawButton(const Canvas& c, float x, float y, std::uint32_t button) {
    const auto line = [&](float x0, float y0, float x1, float y1) {
        c.draw->AddLine(c.At(x + x0, y + y0), c.At(x + x1, y + y1), White, 2.0f * c.scale);
    };
    const auto key = [&](const char* text, float half) {
        c.draw->AddRect(c.At(x - half, y - 10), c.At(x + half, y + 10), White, 4.0f * c.scale, 0,
                        2.0f * c.scale);
        c.Text(x - c.Width(text, 14) / 2, y, White, text, 14);
    };
    if (button & (Cross | Square)) {
        c.draw->AddCircle(c.At(x, y), 11.0f * c.scale, White, 0, 2.0f * c.scale);
    }
    switch (button) {
    case Cross:
        line(-4.5f, -4.5f, 4.5f, 4.5f);
        line(-4.5f, 4.5f, 4.5f, -4.5f);
        break;
    case Square:
        c.draw->AddRect(c.At(x - 5, y - 5), c.At(x + 5, y + 5), White, 0.0f, 0, 2.0f * c.scale);
        break;
    case L2:
        key("L2", 17);
        break;
    case R2:
        key("R2", 17);
        break;
    case R1:
        key("R1", 17);
        break;
    case L3:
        key("L", 12);
        break;
    case R3:
        key("R", 12);
        break;
    }
}

/// In place of the game's own help, whose buttons do other things on the page.
void DrawHelp(const Canvas& c) {
    struct Help {
        const char* name;
        std::uint32_t button, second = 0;
        const char* press = "";
    };
    // L3 and R3 stand for the sticks.
    static constexpr Help list[] = {{"SELECT", Cross}, {"DELETE LIGHT", Square}};
    static constexpr Help light[] = {{"MOVE LIGHT", L3},          {"MOVE LIGHT IN / OUT", R2, L2},
                                     {"ROTATE CAMERA", R3},       {"LIGHT / CAMERA", R1},
                                     {"LIGHT TO CAMERA", R3, 0, "PRESS"}, {"RESTORE DEFAULT", Square}};
    static constexpr Help stage[] = {{"MOVE LIGHT", L3},          {"MOVE LIGHT IN / OUT", R2, L2},
                                     {"AIM LIGHT", R3},           {"LIGHT / CAMERA", R1},
                                     {"LIGHT TO CAMERA", R3, 0, "PRESS"}, {"RESTORE DEFAULT", Square}};
    static constexpr Help view[] = {{"ROTATE CAMERA", L3},       {"TILT CAMERA", L2, R2},
                                    {"ZOOM CAMERA", R3},         {"LIGHT / CAMERA", R1},
                                    {"LIGHT TO CAMERA", R3, 0, "PRESS"}, {"RESTORE DEFAULT", Square}};
    std::span<const Help> rows;
    if (page.Slot() >= 0) {
        rows = page.MovesCamera()                                 ? std::span<const Help>(view)
               : page.Slots()[page.Slot()]->type == Light::Stage ? std::span<const Help>(stage)
                                                                 : std::span<const Help>(light);
    } else if (page.CurrentTab() == Page::Tab::Lighting) {
        rows = list;
    } else if (page.Row() == Page::Roll) {
        rows = std::span<const Help>(light).last(1);
    }
    c.Box(ListLeft, 480, 617, 692, IM_COL32(0, 0, 0, 245));
    float y = 505;
    for (const Help& row : rows) {
        if (row.second) {
            DrawButton(c, 78, y, row.button);
            DrawButton(c, 122, y, row.second);
        } else {
            DrawButton(c, row.press[0] ? 130 : 100, y, row.button);
            c.Text(52, y, Grey, row.press, 14);
        }
        c.Text(182, y, White, row.name, 18);
        y += 33.4f;
    }
}

/// Lines and faces of the scene, over the picture: nothing hides them, so a lamp inside a wall is
/// found.
struct Scene {
    ImDrawList* draw;
    float unit;

    static constexpr float Near = 0.1f;

    [[nodiscard]] static ImVec2 Project(const Vec3& view) {
        return {picture.x + picture.width * 0.5f * (1.0f + view[0] * camera->scale_x / view[2]),
                picture.y + picture.height * 0.5f * (1.0f - view[1] * camera->scale_y / view[2])};
    }
    void Line(const Vec3& from, const Vec3& to, ImU32 color, float width) const {
        Vec3 a = camera->ToView(from), b = camera->ToView(to);
        if (a[2] < Near && b[2] < Near) {
            return;
        }
        if (a[2] > b[2]) {
            std::swap(a, b);
        }
        if (a[2] < Near) {
            const float part = (Near - a[2]) / (b[2] - a[2]);
            for (int i = 0; i < 3; ++i) {
                a[i] += (b[i] - a[i]) * part;
            }
        }
        const ImVec2 p = Project(a), q = Project(b);
        draw->AddLine(p, q, IM_COL32(0, 0, 0, 110), (width + 1.6f) * unit);
        draw->AddLine(p, q, color, width * unit);
    }
    void Face(std::span<const Vec3> corners, ImU32 fill, ImU32 edge) const {
        std::array<ImVec2, 4> points;
        bool in_front = true;
        for (std::size_t i = 0; i < corners.size(); ++i) {
            const Vec3 view = camera->ToView(corners[i]);
            in_front &= view[2] >= Near;
            points[i] = Project(view);
        }
        if (in_front) {
            draw->AddConvexPolyFilled(points.data(), int(corners.size()), fill);
        }
        for (std::size_t i = 0; i < corners.size(); ++i) {
            Line(corners[i], corners[(i + 1) % corners.size()], edge, 1.2f);
        }
    }
};

/// Shows where a light stands, and a stage light's beam: its housing with four flaps, the inner and
/// the outer width as rings, and a line to where it points.
void DrawIcon(ImDrawList* draw, const Light& light, bool current, float unit) {
    if (!camera) {
        return;
    }
    const Vec3 view = camera->ToView(light.position);
    const int alpha = light.visible ? 255 : 110;
    const ImU32 edge = Color(light.Tint(), alpha), fill = Color(light.Tint(), current ? 80 : 40);
    const float depth = std::max(std::abs(view[2]), 0.05f);
    ImVec2 at{view[0] * camera->scale_x / depth, view[1] * camera->scale_y / depth};
    const float past = std::max(std::abs(at.x), std::abs(at.y));
    if (view[2] <= 0.05f || past > 1.0f) {
        // Out of the picture: a diamond at the edge, on the side the light is.
        const float to_edge = 0.96f / std::max(past, 1e-3f);
        const ImVec2 p{picture.x + picture.width * 0.5f * (1.0f + at.x * to_edge),
                       picture.y + picture.height * 0.5f * (1.0f - at.y * to_edge)};
        const float r = 8.0f * unit;
        const ImVec2 diamond[] = {{p.x, p.y - r}, {p.x + r, p.y}, {p.x, p.y + r}, {p.x - r, p.y}};
        draw->AddConvexPolyFilled(diamond, 4, edge);
        draw->AddPolyline(diamond, 4, IM_COL32(0, 0, 0, 160), ImDrawFlags_Closed, 1.5f * unit);
    }
    const Scene scene{draw, unit};
    // Far away it keeps a size that is still seen.
    const float size = std::max(std::sqrt(Dot(view, view)) / 9.0f, 1.0f) * 0.3f;
    // The light's own axes: right, up and forward.
    const Vec3 f = light.type == Light::Stage ? light.direction : Vec3{0, 0, 1};
    const float flat = std::max(std::sqrt(f[0] * f[0] + f[2] * f[2]), 1e-4f);
    const Vec3 r{f[2] / flat, 0, -f[0] / flat};
    const Vec3 u{f[1] * r[2], f[2] * r[0] - f[0] * r[2], -f[1] * r[0]};
    const auto point = [&](float x, float y, float z) {
        Vec3 out = light.position;
        for (int i = 0; i < 3; ++i) {
            out[i] += r[i] * x + u[i] * y + f[i] * z;
        }
        return out;
    };
    if (light.type == Light::Bulb) {
        const Vec3 top = point(0, size * 1.3f, 0), bottom = point(0, -size * 1.3f, 0);
        const Vec3 around[] = {point(size, 0, 0), point(0, 0, size), point(-size, 0, 0), point(0, 0, -size)};
        for (int i = 0; i < 4; ++i) {
            scene.Face(std::array{top, around[i], around[(i + 1) % 4]}, fill, edge);
            scene.Face(std::array{bottom, around[i], around[(i + 1) % 4]}, fill, edge);
        }
        return;
    }
    // The beam leaves the housing at the light's position.
    const float back = -size * 2.2f, flap = size * 1.1f, open = size * 1.7f;
    const int corner_x[] = {-1, 1, 1, -1}, corner_y[] = {-1, -1, 1, 1};
    for (int i = 0; i < 4; ++i) {
        const int j = (i + 1) % 4;
        const float x0 = corner_x[i] * size, y0 = corner_y[i] * size;
        const float x1 = corner_x[j] * size, y1 = corner_y[j] * size;
        scene.Face(std::array{point(x0, y0, back), point(x1, y1, back), point(x1, y1, 0), point(x0, y0, 0)},
                   fill, edge);
        // A flap opens to its own side only.
        const bool level = y0 == y1;
        const auto outside = [&](float x, float y) {
            return level ? point(x, y / size * open, flap) : point(x / size * open, y, flap);
        };
        scene.Face(std::array{point(x0, y0, 0), point(x1, y1, 0), outside(x1, y1), outside(x0, y0)}, fill, edge);
    }
    if (!current) {
        scene.Line(light.position, point(0, 0, size * 5), edge, 1.2f);
        return;
    }
    const float reach = size * 8;
    scene.Line(light.position, point(0, 0, reach * 2), edge, 1.2f);
    constexpr int Parts = 48;
    for (const int width : {light.inner, light.outer}) {
        const float radius = reach * std::tan(float(width) * 0.00872665f);
        Vec3 last = point(radius, 0, reach);
        for (int i = 1; i <= Parts; ++i) {
            const float angle = 6.2831853f * float(i) / Parts;
            const Vec3 next = point(radius * std::cos(angle), radius * std::sin(angle), reach);
            scene.Line(last, next, edge, 1.6f);
            if (width == light.outer && i % (Parts / 4) == 0) {
                scene.Line(light.position, next, Color(light.Tint(), alpha / 2), 1.0f);
            }
            last = next;
        }
    }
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

std::optional<int> TakeRoll() {
    static std::optional<int> taken;
    std::scoped_lock lock{mutex};
    const auto wanted = page.WantedRoll();
    if (wanted == taken) {
        return {};
    }
    taken = wanted;
    return wanted;
}

void Clear() {
    std::scoped_lock lock{mutex};
    camera.reset();
    page.Clear();
}

void SetFont(ImFont* bold) {
    font = bold;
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
    if (!font || !page.Open() || picture.height <= 0.0f) {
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
            const bool in_list = page.Slot() < 0 && page.CurrentTab() == Page::Tab::Lighting;
            const bool current = page.Slot() == i || (in_list && page.Row() == Page::FirstSlot + i);
            DrawIcon(draw, *light, current, scale);
        }
    }
    canvas.Box(ListLeft, 100, ListRight + 40, 374, IM_COL32(0, 0, 0, 255));
    if (page.Slot() >= 0) {
        DrawLight(canvas);
    } else if (page.CurrentTab() == Page::Tab::Lighting) {
        DrawList(canvas);
    } else {
        DrawRow(canvas, 0, {.name = "SHIP"}, page.Row() == Page::Ship);
        DrawRow(canvas, 1, {.name = "ROLL", .value = std::to_string(page.ShownRoll(camera)) + "°"},
                page.Row() == Page::Roll);
    }
    DrawHelp(canvas);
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
