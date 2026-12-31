// SPDX-License-Identifier: GPL-2.0-or-later
#include "photo_game.h"
#include "photo_page.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <iterator>
#include <mutex>
#include <optional>
#include <span>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

#include "imgui.h"
#include "photo_rewind.h"
#include "video_core/renderer_vulkan/vk_photo_page.h"

using namespace Vulkan::Photo;

namespace {

GameSettings Game() {
    float values[5];
    int choices[4];
    const int row = runtime_wipeout_photo_row(); // outside photo mode, too: it forgets the menu there
    if (!runtime_wipeout_photo_settings(values, choices)) {
        return {};
    }
    auto game = GameSettings::From(values, choices);
    game.row = row;
    game.roll = int(std::lround(runtime_wipeout_photo_roll()));
    if (Vec3 place; runtime_wipeout_photo_ship_place(place.data())) {
        game.ship = place;
    }
    return game;
}

std::mutex mutex;
Page page; // all under mutex
std::atomic<bool> page_open{false}, lights_open{false}, focus_shown{false}, hud_shown{true}; // read for every draw
std::atomic<bool> takes_photo{false}, cancels_photo{false};
std::atomic<float> photo_progress{0};
const char* photo_note = nullptr; // both under mutex
std::chrono::steady_clock::time_point photo_note_until;
std::optional<Camera> camera; // the last one: a frame without a camera keeps it

struct Picture {
    float x = 0, y = 0, width = 0, height = 0;
} picture; // present thread
std::vector<float> distances; ///< along the camera's forward axis, in rows that fill the picture
int distances_width = 0;
ImFont* font = nullptr;

constexpr ImU32 White = IM_COL32(255, 255, 255, 255);
constexpr ImU32 Dim = IM_COL32(255, 255, 255, 130);
constexpr ImU32 Off = IM_COL32(172, 172, 172, 255);
constexpr ImU32 Black = IM_COL32(0, 0, 0, 255);
constexpr ImU32 Red = IM_COL32(240, 0, 0, 255);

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
    /// The game's bar: `step` is where its upper edge comes down, from the right end.
    void Bar(float x0, float x1, float y, float step, ImU32 color, bool filled = true) const {
        const float low = step > 6 ? y - 6.5f : y - 12.5f + step;
        const ImVec2 shape[] = {At(x0, y - 12.5f), At(std::max(x1 - step, x0), y - 12.5f),
                                At(std::max(x1 - step + 6, x0), low), At(x1, low), At(x1, y + 12.5f),
                                At(x0, y + 12.5f)};
        if (filled) {
            // Not convex: in two parts.
            draw->AddRectFilled(shape[0], At(std::max(x1 - step, x0), y + 12.5f), color);
            const ImVec2 rest[] = {shape[1], shape[2], shape[3], shape[4],
                                   At(std::max(x1 - step, x0), y + 12.5f)};
            draw->AddConcavePolyFilled(rest, 5, color);
        } else {
            draw->AddPolyline(shape, 6, color, ImDrawFlags_Closed, scale);
        }
    }
    /// A bar filled up to `level`, 0 to 1. What is written on it stays readable.
    void Level(float x0, float x1, float y, float level, ImU32 color) const {
        Bar(x0, x1, y, 18, IM_COL32(0, 0, 0, 120));
        Bar(x0, std::max(x0 + (x1 - x0) * std::clamp(level, 0.0f, 1.0f), x0 + 1), y, 18, color);
        Bar(x0, x1, y, 18, color, false);
    }
    /// Points to the right with side 1, to the left with -1.
    void Arrow(float x, float y, float side, ImU32 color) const {
        const ImVec2 shape[] = {At(x + side, y - 5.5f), At(x + side * 6, y - 5.5f), At(x + side * 12, y),
                                At(x + side * 6, y + 5.5f), At(x + side, y + 5.5f)};
        draw->AddConvexPolyFilled(shape, 5, color);
    }
    /// Dim on the side where there is nothing more.
    void Arrows(float x, float y, bool less, bool more) const {
        Arrow(x, y, -1.0f, less ? White : Dim);
        Arrow(x, y, 1.0f, more ? White : Dim);
    }
    /// More rows above (-1) or below (1).
    void More(float x, float y, float way) const {
        const ImVec2 shape[] = {At(x - 10, y - 5 * way), At(x, y + 5 * way), At(x + 10, y - 5 * way)};
        draw->AddTriangleFilled(shape[0], shape[1], shape[2], White);
        draw->AddPolyline(shape, 3, Black, ImDrawFlags_Closed, 2.0f * scale);
    }
};

// Where the game's own list is.
constexpr float ListLeft = 31, Values = 384, ListRight = 569, FirstRow = 125.5f, Pitch = 33.3f;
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
    int sign = -1; ///< of a type of light
    bool less = true, more = true; ///< there is a value on that side
    bool wraps = false;            ///< from the end back to the start
    bool enabled = true;
};

/// A sign for each type of light, 18 across, around the middle `x`, `y`.
void DrawSign(const Canvas& c, float x, float y, int type) {
    const float width = 1.8f * c.scale;
    const auto line = [&](float x0, float y0, float x1, float y1) {
        c.draw->AddLine(c.At(x + x0, y + y0), c.At(x + x1, y + y1), White, width);
    };
    const auto arc = [&](float middle_y, float radius, float from, float to) {
        c.draw->PathArcTo(c.At(x, y + middle_y), radius * c.scale, from, to);
        c.draw->PathStroke(White, 0, width);
    };
    switch (type) {
    case Light::Stage:
        c.draw->AddRect(c.At(x - 3, y - 3), c.At(x + 3, y + 3), White, 0.0f, 0, width);
        line(-3, -7, 3, -7);
        line(-3, 7, 3, 7);
        line(-7, -3, -7, 3);
        line(7, -3, 7, 3);
        break;
    case Light::Bulb:
        arc(-2, 5, 2.2f, 7.22f);
        line(-3, 3, 3, 3);
        line(-2, 7, 2, 7);
        break;
    case Light::Softbox: {
        const ImVec2 box[] = {c.At(x - 1, y - 7), c.At(x - 1, y + 7), c.At(x - 6, y + 2), c.At(x - 6, y - 2)};
        c.draw->AddPolyline(box, 4, White, ImDrawFlags_Closed, width);
        line(2.5f, -4, 6, -4);
        line(2.5f, 0, 7, 0);
        line(2.5f, 4, 6, 4);
        break;
    }
    case Light::RingLight:
        arc(0, 7, 2.1f, 7.33f);
        break;
    case Light::Bar:
        c.draw->AddRect(c.At(x - 7, y - 2), c.At(x + 7, y + 2), White, 0.0f, 0, width);
        for (const float at : {-4.0f, 0.0f, 4.0f}) {
            line(at, -7, at, -5);
            line(at, 5, at, 7);
        }
        break;
    case Light::Paint:
        c.draw->PathLineTo(c.At(x - 5, y + 5));
        c.draw->PathBezierCubicCurveTo(c.At(x - 4, y - 9), c.At(x + 4, y + 9), c.At(x + 5, y - 5));
        c.draw->PathStroke(White, 0, width);
        c.Box(x - 7, y + 3, x - 3, y + 7, White);
        c.Box(x + 3, y - 7, x + 7, y - 3, White);
        break;
    }
}

/// As the game draws its rows: a bar for the name, one for the value, the selected ones red.
void DrawRow(const Canvas& c, int line, const Row& row, bool selected) {
    const float y = FirstRow + Pitch * float(line);
    const ImU32 color = selected ? Red : row.enabled ? Black : Off;
    const ImU32 text = row.enabled ? White : IM_COL32(205, 205, 205, 255);
    c.Bar(ListLeft, 376, y, 6, color);
    if (selected) {
        c.Arrow(ListLeft + 8, y, 1.0f, White);
    }
    c.Text(ListLeft + 25, y, text, row.name.c_str(), 18);
    if (row.arrows) {
        c.Arrows(361, y, row.enabled && row.less && (row.wraps || row.level != 0.0f),
                 row.enabled && row.more && (row.wraps || row.level < 1.0f));
    }
    if (row.value.empty()) {
        return;
    }
    const float right = selected ? ListRight + 40 : ListRight;
    if (row.level < 0.0f || !row.enabled) {
        c.Bar(Values, right, y, 18, color);
    } else {
        c.Level(Values, right, y, row.level, color);
    }
    c.Text(Values + 8, y, text, row.value.c_str(), 18);
    if (row.tint) {
        c.Box(right - 34, y - 4, right - 6, y + 9, Color(*row.tint));
    }
    if (row.sign >= 0) {
        DrawSign(c, right - (row.tint ? 47.0f : 20.0f), y + 1, row.sign);
    }
}

/// The heading of the game's menus.
void DrawHeading(const Canvas& c, const char* text) {
    c.draw->PathArcTo(c.At(38, 58), 10 * c.scale, -1.5708f, 1.5708f);
    c.draw->PathLineTo(c.At(34, 68));
    c.draw->PathLineTo(c.At(34, 48));
    c.draw->PathFillConvex(White);
    c.Text(58, 58, White, text, 27);
    c.Box(33, 72, 615, 75, White);
}

std::string Percent(int value) {
    return std::to_string(value) + "%";
}

/// How far back the race is shown.
std::string PastTime() {
    static_assert(Past::Second == PhotoRewind::StepsPerSecond);
    char text[16] = "NOW";
    if (page.Back()) {
        std::snprintf(text, sizeof(text), "-%.1f S", float(page.Back()) / Past::Second);
    }
    return text;
}

void DrawTabs(const Canvas& c) {
    float x = 33;
    const auto key = [&](const char* name) {
        c.draw->AddRect(c.At(x, 18), c.At(x + 34, 38), White, 3.0f * c.scale, 0, 2.0f * c.scale);
        c.Text(x + 17 - c.Width(name, 14) / 2, 28, White, name, 14);
        x += 42;
    };
    const auto tab = [&](const char* name, Page::Tab which) {
        const float width = c.Width(name, 14) + 26;
        c.Bar(x, x + width, 28, 6, page.CurrentTab() == which ? Red : Black);
        c.Text(x + 11, 28, White, name, 14);
        x += width + 8;
    };
    key("L1");
    tab("PHOTO MODE", Page::Tab::Game);
    tab("LIGHTING", Page::Tab::Lighting);
    tab("EFFECTS", Page::Tab::Effects);
    tab(page.Back() ? ("REWIND " + PastTime()).c_str() : "REWIND", Page::Tab::Rewind);
    key("R1");
}

/// The ship's team as the game's menus write it.
std::string Team() {
    const char* const known = runtime_wipeout_photo_ship();
    if (!known) {
        return "SWITCH";
    }
    // Without the kind of ship: Feisar2048_S, Feisar_C1.
    std::string team{known};
    team.resize(std::min({team.size(), team.find("2048"), team.find("_C1"), team.find("_VR"), team.find("_Proto")}));
    for (const auto& [name, shown] : {std::pair{"AG_Systems", "AG-SYSTEMS"}, {"Ag_Systems", "AG-SYSTEMS"},
                                      {"EGX", "EG-X"}, {"Goteki", "GOTEKI 45"}, {"VanUber", "VAN-UBER"}}) {
        if (team == name) {
            return shown;
        }
    }
    for (char& letter : team) {
        letter = letter >= 'a' && letter <= 'z' ? char(letter - 'a' + 'A') : letter;
    }
    return team;
}

/// As the game orders them: HUD DISPLAY starts with OFF, the others with ON.
Row Choice(const char* name, bool on, bool first) {
    return {.name = name, .value = on ? "ON" : "OFF", .less = on != first, .more = on == first};
}

void DrawGame(const Canvas& c) {
    const GameSettings game = Game();
    char roll[16];
    const int degrees = page.ShownRoll(game);
    std::snprintf(roll, sizeof(roll), "%d°", degrees);
    const auto percent = [](const char* name, int value) {
        return Row{.name = name, .value = Percent(value), .level = float(value) / 100};
    };
    static constexpr const char* cameras[] = {"CLOSE", "TRACK", "INTERNAL"};
    static_assert(std::size(cameras) == GameSettings::Kinds);
    const Row rows[] = {
        {.name = "CAMERA", .value = cameras[game.camera],
         .less = game.camera > 0, .more = game.camera + 1 < GameSettings::Kinds},
        Choice("HUD DISPLAY", game.hud, false),
        percent("EXPOSURE", game.exposure),
        Choice("MOTION BLUR", game.motion_blur, true),
        {.name = "SHUTTER SPEED", .value = Percent(game.shutter),
         .level = game.shutter <= 100 // the game's own in the first half
                      ? float(game.shutter) / 200
                      : 0.5f + 0.5f * float(game.shutter - 100) / (Page::LongestShutter - 100)},
        Choice("DEPTH OF FIELD", game.depth_of_field, true),
        percent("APERTURE", game.aperture),
        percent("FOCUS", game.focus),
        Choice("FOCUS GUIDE", page.Guides(), false),
        {.name = "SHIP", .value = Team()},
        {.name = "ROLL", .value = roll, .level = float(degrees + 180) / 360, .wraps = true},
    };
    static_assert(std::size(rows) == Page::GameRows);
    for (int i = 0; i < Page::GameRows; ++i) {
        Row row = rows[i];
        row.enabled = Page::HasRow(game, i);
        DrawRow(c, i, row, page.Row() == i);
    }
}

/// The last seconds from left to right, as a row of the menu over the whole width.
void DrawTimeline(const Canvas& c) {
    constexpr float Left = 40, Right = 1240, Line = 600;
    const auto at = [](int step) { return Right - (Right - Left) * float(step) / PhotoRewind::MaxSteps; };
    const int steps = PhotoRewind::Steps();
    const float x = at(page.Back());
    c.Level(Left, Right, Line, (x - Left) / (Right - Left), Red);
    for (int second = 0; second * Past::Second <= PhotoRewind::MaxSteps; ++second) {
        // Dim where the race has not yet gone on for as long.
        const ImU32 color = second * Past::Second <= steps ? White : Dim;
        const float tick = at(second * Past::Second);
        if (tick > Left && tick < Right) {
            c.Box(tick - 1, Line + 4.5f, tick + 1, Line + 12.5f, color);
        }
        const std::string name = second ? "-" + std::to_string(second) : "NOW";
        const float width = c.Width(name.c_str(), 14);
        const float from = std::clamp(tick - width / 2, Left, Right - width);
        c.Text(from + 1, Line + 28, Black, name.c_str(), 14);
        c.Text(from, Line + 27, color, name.c_str(), 14);
    }
    const std::string time = PastTime();
    const float width = c.Width(time.c_str(), 18);
    c.Text(x - Left > width + 40 ? x - width - 24 : x + 10, Line, White, time.c_str(), 18);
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
                 .value = light->visible ? Light::Name(light->type) : "OFF",
                 .arrows = false,
                 .tint = light->Tint(),
                 .sign = light->type});
        } else {
            row({.name = "EMPTY SLOT", .arrows = false});
        }
    }
    row({.name = "SCENE LIGHT", .value = Percent(page.Scene()), .level = float(page.Scene()) / 200.0f});
}

void DrawEffects(const Canvas& c) {
    DrawRow(c, 0, Choice("ENGINE LIGHT", page.Engine(), true), page.Row() == Page::EngineLight);
    const int brightness = page.BrightnessOfEngine();
    DrawRow(c, 1, {.name = "ENGINE BRIGHTNESS", .value = Percent(brightness), .level = float(brightness) / 200,
                   .enabled = page.Engine()},
            page.Row() == Page::EngineBrightness);
}

void DrawLight(const Canvas& c) {
    const Light& light = *page.Slots()[page.Slot()];
    char text[32];
    // Eight rows fit in the place of the game's list. It scrolls when the selection leaves them.
    static int first = 0;
    const auto place = [&](int row) {
        int at = 0;
        for (int i = 0; i < row; ++i) {
            at += Page::HasRow(light, i);
        }
        return at;
    };
    const int count = place(Page::LightRows), selected = place(page.Row());
    first = std::clamp(std::clamp(first, selected - (ListLines - 1), selected), 0, std::max(count - ListLines, 0));
    if (first > 0) {
        c.More(203, FirstRow - 24, -1);
    }
    if (first + ListLines < count) {
        c.More(203, FirstRow + Pitch * ListLines - 9, 1);
    }
    auto row = [&, index = 0](const Row& r) mutable {
        const int current = index++;
        const int at = place(current) - first;
        if (Page::HasRow(light, current) && at >= 0 && at < ListLines) {
            DrawRow(c, at, r, page.Row() == current);
        }
    };
    row({.name = "TYPE", .value = Light::Name(light.type), .sign = light.type});
    row({.name = "VISIBILITY", .value = light.visible ? "ON" : "OFF"});
    row({.name = "BRIGHTNESS", .value = Percent(light.brightness), .level = float(light.brightness) / 100});
    std::snprintf(text, sizeof(text), "%.1f M", float(light.size) / 10);
    row({.name = "SIZE", .value = text, .level = float(light.size) / Light::Largest});
    std::snprintf(text, sizeof(text), "%d°", light.hue);
    row({.name = "HUE", .value = text, .level = float(light.hue) / 360, .tint = light.Tint(), .wraps = true});
    row({.name = "SATURATION", .value = Percent(light.saturation), .level = float(light.saturation) / 100});
    row({.name = "RANGE", .value = std::to_string(light.range) + " M", .level = float(light.range) / Light::Farthest});
    row({.name = "SHADOWS", .value = light.shadows ? "ON" : "OFF"});
    row({.name = "LIGHTS",
         .value = light.lights == Lamp::Ships ? "SHIPS"
                  : light.lights == Lamp::Track ? "TRACK" : "EVERYTHING"});
    row({.name = "PATH", .value = std::to_string(light.path.Count()) + (light.path.Count() == 1 ? " POINT" : " POINTS"), .arrows = false});
    row({.name = "STREAK", .value = Percent(light.streak), .level = float(light.streak) / 100});
    row({.name = "BRUSH", .value = light.brush_bar ? "BAR" : "ROUND"});
    std::snprintf(text, sizeof(text), "%d.%02d TURNS", light.twist / 4, light.twist % 4 * 25);
    row({.name = "TWIST", .value = light.twist ? text : "OFF", .level = float(light.twist) / 20});
    row({.name = "PIVOT", .value = light.pivot_end ? "END" : "MIDDLE"});
    row({.name = "SEGMENTS", .value = light.segments > 1 ? std::to_string(light.segments) : "OFF", .level = float(light.segments - 1) / 19});
    const int end_hue = (light.hue + light.end_hue) % 360;
    std::snprintf(text, sizeof(text), "%d°", end_hue);
    row({.name = "HUE 2", .value = text, .level = float(end_hue) / 360, .tint = light.Tint(light.end_hue), .wraps = true});
    for (const auto& [name, width] : {std::pair{"INNER BEAM", light.inner}, {"OUTER BEAM", light.outer}}) {
        std::snprintf(text, sizeof(text), "%d°", width);
        row({.name = name, .value = text, .level = float(width) / 140});
    }
    std::snprintf(text, sizeof(text), "%d°", light.turned);
    row({.name = "ROTATE", .value = text, .level = float(light.turned + 90) / 180});
}

// Beside the buttons of the pad.
constexpr std::uint32_t LeftStick = 1u << 30, RightStick = 1u << 31;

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
    if (button & (Cross | Circle | Square | Triangle)) {
        c.draw->AddCircle(c.At(x, y), 11.0f * c.scale, White, 0, 2.0f * c.scale);
    }
    switch (button) {
    case Cross:
        line(-4.5f, -4.5f, 4.5f, 4.5f);
        line(-4.5f, 4.5f, 4.5f, -4.5f);
        break;
    case Circle:
        c.draw->AddCircle(c.At(x, y), 5.5f * c.scale, White, 0, 2.0f * c.scale);
        break;
    case Triangle:
        c.draw->AddTriangle(c.At(x, y - 6.5f), c.At(x + 6, y + 4), c.At(x - 6, y + 4), White, 2.0f * c.scale);
        break;
    case Square:
        c.draw->AddRect(c.At(x - 5, y - 5), c.At(x + 5, y + 5), White, 0.0f, 0, 2.0f * c.scale);
        break;
    case Left:
    case Right:
    case Up:
    case Down: {
        const float along = button == Left || button == Right ? 1.0f : 0.0f, way = button == Right || button == Down ? 1.0f : -1.0f;
        const auto at = [&](float ahead, float aside) {
            return c.At(x + way * (along * ahead + (1 - along) * aside), y + way * (along * aside + (1 - along) * ahead));
        };
        c.draw->AddRect(c.At(x - 11, y - 11), c.At(x + 11, y + 11), White, 4.0f * c.scale, 0, 2.0f * c.scale);
        c.draw->AddTriangleFilled(at(5, 0), at(-4, 5), at(-4, -5), White);
        break;
    }
    case L1: return key("L1", 17);
    case R1: return key("R1", 17);
    case L2: return key("L2", 17);
    case R2: return key("R2", 17);
    case L3: return key("L3", 17);
    case R3: return key("R3", 17);
    case LeftStick:
    case RightStick:
        c.draw->AddCircle(c.At(x, y), 11.0f * c.scale, White, 0, 2.0f * c.scale);
        c.Text(x - c.Width(button == LeftStick ? "L" : "R", 14) / 2, y, White, button == LeftStick ? "L" : "R", 14);
        break;
    }
}

/// In place of the game's own help, whose buttons do other things on the page.
void DrawHelp(const Canvas& c) {
    struct Help {
        const char* name;
        std::uint32_t button, second = 0;
    };
    static constexpr Help game[] = {{"ROTATE CAMERA", LeftStick}, {"PAN CAMERA", LeftStick, Square},
                                    {"ZOOM CAMERA", RightStick},  {"TILT CAMERA", L2, R2},
                                    {"RESET CAMERA", L3},         {"SWITCH TAB", L1, R1}};
    static constexpr Help used[] = {{"ADJUST LIGHT", Cross}, {"DELETE LIGHT", Square}, {"SWITCH TAB", L1, R1}};
    static constexpr Help empty[] = {{"ADD LIGHT", Cross}, {"SWITCH TAB", L1, R1}};
    const bool aims = page.Slot() >= 0 && page.Slots()[page.Slot()]->LampType() != Light::Bulb;
    const char* const right_stick = aims ? "AIM LIGHT" : "ROTATE CAMERA";
    const Help light[] = {{page.Slot() >= 0 && page.Slots()[page.Slot()]->type == Light::Paint ? "MOVE THE PATH" : "MOVE LIGHT", LeftStick},
                          {right_stick, RightStick},
                          {"NEARER / FURTHER", L2, R2}, {"MOVE THE CAMERA", R1},
                          page.Row() == Page::PathPoints && page.Slot() >= 0 ? Help{"EDIT THE PATH", Cross} : Help{"LIGHT TO CAMERA", R3},
                          {"RESTORE DEFAULT", Square}};
    std::vector<Help> path;
    if (page.EditsPath()) {
        const Path& edited = page.Slots()[page.Slot()]->path;
        const bool all = edited.chosen == Path::All, handle = edited.handle.has_value();
        path = {{"SELECT POINT", Left, Right}};
        if (!all) {
            path.push_back({"SELECT HANDLE", Up, Down});
        }
        path.push_back({"ADD POINT", Cross});
        path.push_back({all ? "RESET THE PATH" : handle ? "REMOVE HANDLE" : "REMOVE POINT", Square});
        if (!all) {
            path.push_back({!edited.HasAllHandles()                ? "ADD HANDLES"
                            : edited.points[edited.chosen].split ? "JOIN HANDLES" : "SPLIT HANDLES", L1});
        }
        path.push_back({all ? "MOVE THE PATH" : handle ? "MOVE HANDLE" : "MOVE POINT", LeftStick});
        path.push_back({right_stick, RightStick});
        path.push_back({"NEARER / FURTHER", L2, R2});
        path.push_back({"MOVE THE CAMERA", R1});
    }
    static constexpr Help view[] = {{"ROTATE CAMERA", LeftStick}, {"PAN CAMERA", LeftStick, Square},
                                    {"ZOOM CAMERA", RightStick},  {"TILT CAMERA", L2, R2},
                                    {"RESET CAMERA", L3},         {"MOVE THE LIGHT", R1}};
    // The track camera stays in its place, the internal one in its ship.
    const int kind = Game().camera;
    std::span<const Help> rows = std::span<const Help>(game).subspan(kind == GameSettings::Close   ? 0
                                                                     : kind == GameSettings::Track ? 2
                                                                                                   : 5);
    if (page.Slot() >= 0) {
        rows = page.MovesCamera() ? std::span<const Help>(view)
               : page.EditsPath() ? std::span<const Help>(path) : std::span<const Help>(light);
    } else if (page.CurrentTab() == Page::Tab::Lighting) {
        const int row = page.Row();
        rows = row == Page::SceneLight ? std::span<const Help>(empty).last(1)
               : page.Slots()[row]     ? std::span<const Help>(used)
                                       : std::span<const Help>(empty);
    } else if (page.CurrentTab() == Page::Tab::Effects) {
        rows = std::span<const Help>(empty).last(1);
    }
    if (page.CurrentTab() == Page::Tab::Rewind) {
        DrawButton(c, 590, 672, Square);
        c.Text(609, 672, White, "BACK TO NOW", 24);
    }
    if (page.CurrentTab() != Page::Tab::Lighting) {
        DrawButton(c, 826, 672, Cross);
        c.Text(845, 672, White, "TAKE PHOTO", 24);
    }
    DrawButton(c, 1031, 672, Triangle);
    c.Text(1050, 672, White, "HIDE UI", 24);
    DrawButton(c, 1168, 672, Circle);
    c.Text(1189, 672, White, page.EditsPath() ? "DONE" : "BACK", 24);
    if (page.CurrentTab() == Page::Tab::Rewind) {
        return;
    }
    // At the bottom like the game's, whose rows these are.
    constexpr ImU32 Shade = IM_COL32(50, 50, 50, 150);
    float y = 673.5f - 33.3f * float(rows.size() - 1);
    c.Box(33, y - 24, 615, y - 21, White);
    for (const Help& row : rows) {
        c.Box(33, y - 15, 167, y + 15, Shade);
        c.Box(170, y - 15, 615, y + 15, Shade);
        if (row.second) {
            DrawButton(c, 78, y, row.button);
            DrawButton(c, 122, y, row.second);
        } else {
            DrawButton(c, 100, y, row.button);
        }
        c.Text(182, y, White, row.name, 21);
        y += 33.3f;
    }
}

/// While a photo is taken: how much of it is done, in the look of the timeline.
void DrawPhoto(const Canvas& c) {
    constexpr float Left = 390, Right = 890, Line = 640;
    c.Level(Left, Right, Line, photo_progress.load(std::memory_order_relaxed), Red);
    c.Text(Left + 12, Line, White, "TAKING PHOTO", 18);
    DrawButton(c, 603, 672, Circle);
    c.Text(622, 672, White, "CANCEL", 24);
}

/// In the corner no tab uses.
void DrawPhotoNote(const Canvas& c) {
    if (!photo_note || std::chrono::steady_clock::now() > photo_note_until) {
        return;
    }
    const float width = c.Width(photo_note, 18);
    c.Bar(1240 - width - 36, 1240, 58, 18, Red);
    c.Text(1240 - width - 24, 58, White, photo_note, 18);
}

/// A place on the screen and its distance along the camera's forward axis.
struct Spot {
    float x, y, distance;
};

/// How much of the icon is in front of the scene there, from 0 to 1.
float InFront(const Spot& spot) {
    const int width = distances_width, height = width > 0 ? int(distances.size()) / width : 0;
    const float x = (spot.x - picture.x) / picture.width * float(width) - 0.5f;
    const float y = (spot.y - picture.y) / picture.height * float(height) - 0.5f;
    if (!(x >= 0 && y >= 0 && x < float(width - 1) && y < float(height - 1))) {
        return 1.0f;
    }
    const int left = int(x), top = int(y);
    const float across = x - float(left), down = y - float(top);
    const auto seen = [&](int i, int j) {
        return distances[(top + j) * width + left + i] >= spot.distance * 0.99f - 0.02f ? 1.0f : 0.0f;
    };
    return (seen(0, 0) * (1 - across) + seen(1, 0) * across) * (1 - down) +
           (seen(0, 1) * (1 - across) + seen(1, 1) * across) * down;
}

ImU32 Faded(ImU32 color, float shows) {
    return (color & ~IM_COL32_A_MASK) | ImU32(float(color >> IM_COL32_A_SHIFT) * shows + 0.5f) << IM_COL32_A_SHIFT;
}

/// The parts of a line that are in front of the scene.
void DrawLine(ImDrawList* draw, const Spot& from, const Spot& to, ImU32 color, float width, float unit) {
    const float length = std::hypot(to.x - from.x, to.y - from.y);
    const int steps = std::clamp(int(length / (2.0f * unit)), 1, 600);
    const auto spot = [&](float part) { // the distance's inverse is even along a line on the screen
        return Spot{from.x + (to.x - from.x) * part, from.y + (to.y - from.y) * part,
                    1.0f / (1.0f / from.distance + (1.0f / to.distance - 1.0f / from.distance) * part)};
    };
    int start = -1; // of the part that is in front
    for (int step = 0; step <= steps; ++step) {
        const bool shows = step < steps && InFront(spot((float(step) + 0.5f) / float(steps))) > 0.5f;
        if (shows && start < 0) {
            start = step;
        } else if (!shows && start >= 0) {
            const Spot a = spot(float(start) / float(steps)), b = spot(float(step) / float(steps));
            draw->AddLine({a.x, a.y}, {b.x, b.y}, IM_COL32(0, 0, 0, 110), (width + 1.6f) * unit);
            draw->AddLine({a.x, a.y}, {b.x, b.y}, color, width * unit);
            start = -1;
        }
    }
}

/// Lines of the scene.
struct Scene {
    ImDrawList* draw;
    float unit;

    static constexpr float Near = 0.1f;

    [[nodiscard]] static Spot Project(const Vec3& view) {
        return {picture.x + picture.width * 0.5f * (1.0f + view[0] * camera->scale_x / view[2]),
                picture.y + picture.height * 0.5f * (1.0f - view[1] * camera->scale_y / view[2]), view[2]};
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
        DrawLine(draw, Project(a), Project(b), color, width, unit);
    }
    void Dot(const Vec3& at, ImU32 color, float radius) const {
        if (const Vec3 view = camera->ToView(at); view[2] >= Near) {
            const Spot spot = Project(view);
            draw->AddCircleFilled({spot.x, spot.y}, radius * unit, Faded(color, InFront(spot)));
        }
    }
};

/// A light's icon as it looks when the camera faces it: the scene's own view stretches things towards
/// the picture's edge and near the camera. Its place, its axis on the screen and, but for close up,
/// its size are the scene's.
class IconView {
public:
    /// `at` in front of the camera, `axis` of unit length, `size` half the icon's width.
    IconView(ImDrawList* draw_, float unit_, const Vec3& at_, const Vec3& axis, float size) : draw{draw_}, unit{unit_}, at{at_} {
        const Vec3 view = camera->ToView(at);
        const float distance = std::sqrt(Dot(view, view));
        const float flat = std::max(std::sqrt(view[0] * view[0] + view[2] * view[2]), 1e-4f);
        forward = {view[0] / distance, view[1] / distance, view[2] / distance};
        right = {view[2] / flat, 0, -view[0] / flat};
        up = {forward[1] * right[2], forward[2] * right[0] - forward[0] * right[2], -forward[1] * right[0]};
        middle = Scene::Project(view);
        const float in_scene = picture.height * 0.5f * camera->scale_y / distance;
        scale = std::min(in_scene, 36.0f * unit / size);
        smaller = scale / in_scene;
        depth = std::max(distance, 16.0f * size);
        // Turned to go along the light's line in the scene.
        const Vec3 way = Turn(axis);
        const float x = Dot(way, right), y = Dot(way, up), length = std::sqrt(x * x + y * y);
        const float scene_x = (way[0] * view[2] - view[0] * way[2]) * camera->scale_x * picture.width;
        const float scene_y = (way[1] * view[2] - view[1] * way[2]) * camera->scale_y * picture.height;
        const float turn = std::atan2(x * scene_y - y * scene_x, x * scene_x + y * scene_y) * std::min(length * 4, 1.0f);
        cosine = std::cos(turn);
        sine = std::sin(turn);
    }
    [[nodiscard]] Spot Project(const Vec3& world) const {
        const Vec3 way = Turn({world[0] - at[0], world[1] - at[1], world[2] - at[2]});
        const float x = Dot(way, right), y = Dot(way, up);
        const float to_screen = scale * depth / std::max(depth + Dot(way, forward), depth * 0.1f);
        return {middle.x + (x * cosine - y * sine) * to_screen, middle.y - (x * sine + y * cosine) * to_screen,
                std::max(middle.distance + way[2] * smaller, Scene::Near)};
    }
    /// Whether a side at `centre` that looks along `out` is seen from its front.
    [[nodiscard]] bool Sees(const Vec3& centre, const Vec3& out) const {
        const Vec3 way = Turn({centre[0] - at[0], centre[1] - at[1], centre[2] - at[2]}), side = Turn(out);
        return Dot(side, way) + Dot(side, forward) * depth < 0;
    }
    void Line(const Vec3& from, const Vec3& to, ImU32 color, float width) const {
        DrawLine(draw, Project(from), Project(to), color, width, unit);
    }
    /// Three or four corners in a row around it.
    void Fill(std::span<const Vec3> corners, ImU32 fill) const {
        constexpr int Parts = 32; // each corner of a part fades by itself
        draw->PrimReserve(Parts * Parts * 6, (Parts + 1) * (Parts + 1));
        const auto first = draw->_VtxCurrentIdx;
        for (int j = 0; j <= Parts; ++j) {
            for (int i = 0; i <= Parts; ++i) {
                const float x = float(i) / Parts, y = float(j) / Parts;
                Vec3 at_part;
                for (int k = 0; k < 3; ++k) {
                    const float top = corners[0][k] + (corners[1][k] - corners[0][k]) * x;
                    const float bottom = corners.back()[k] + (corners[2][k] - corners.back()[k]) * x;
                    at_part[k] = top + (bottom - top) * y;
                }
                const Spot spot = Project(at_part);
                draw->PrimWriteVtx({spot.x, spot.y}, ImGui::GetFontTexUvWhitePixel(), Faded(fill, InFront(spot)));
            }
        }
        for (int j = 0; j < Parts; ++j) {
            for (int i = 0; i < Parts; ++i) {
                const auto corner = first + j * (Parts + 1) + i;
                for (const int step : {0, 1, Parts + 2, 0, Parts + 2, Parts + 1}) {
                    draw->PrimWriteIdx(ImDrawIdx(corner + step));
                }
            }
        }
    }
    void Outline(std::span<const Vec3> corners, ImU32 edge) const {
        for (std::size_t i = 0; i < corners.size(); ++i) {
            Line(corners[i], corners[(i + 1) % corners.size()], edge, 1.6f);
        }
    }
    void Face(std::span<const Vec3> corners, ImU32 fill, ImU32 edge) const {
        Fill(corners, fill);
        Outline(corners, edge);
    }

private:
    [[nodiscard]] static Vec3 Turn(const Vec3& world) {
        return {Dot(world, camera->right), Dot(world, camera->up), Dot(world, camera->forward)};
    }

    ImDrawList* draw;
    float unit;
    Vec3 at, right, up, forward; ///< the axes as the camera has them, forward to the light
    Spot middle;
    float scale, smaller, depth, cosine, sine;
};

/// Shows where a light stands and points: a lamp with four loose flaps and a line. Its light widens
/// from one outline to the next, with the inner beam, or the panel's own shape, in dots.
void DrawIcon(ImDrawList* draw, const Light& light, float unit) {
    if (!camera) {
        return;
    }
    const Vec3 view = camera->ToView(light.position);
    const int alpha = light.visible ? 255 : 110;
    const ImU32 edge = Color(light.Tint(), alpha), fill = Color(light.Tint(), 80);
    const float depth = std::max(std::abs(view[2]), 0.05f);
    const float past = std::max(std::abs(view[0] * camera->scale_x), std::abs(view[1] * camera->scale_y)) / depth;
    if (view[2] <= 0.05f || past > 1.0f) {
        // Out of the picture: a diamond at the edge, on the side the light is.
        const float to_edge = 0.96f / std::max(past, 1e-3f);
        const Spot p = Scene::Project({view[0] * to_edge, view[1] * to_edge, depth});
        const float r = 8.0f * unit;
        const ImVec2 diamond[] = {{p.x, p.y - r}, {p.x + r, p.y}, {p.x, p.y + r}, {p.x - r, p.y}};
        draw->AddConvexPolyFilled(diamond, 4, edge);
        draw->AddPolyline(diamond, 4, IM_COL32(0, 0, 0, 160), ImDrawFlags_Closed, 1.5f * unit);
    }
    const Scene scene{draw, unit};
    // Smaller with the distance, as things in the scene are; only far away it stays large enough to see.
    const float in_scene = picture.height * 0.5f * camera->scale_y / std::sqrt(Dot(view, view));
    const float size = std::max(0.3f, 11.0f * unit / in_scene);
    // The light's own axes: right, up and forward.
    const Vec3 f = light.LampType() == Light::Bulb ? Vec3{0, 0, 1} : light.direction;
    const auto [r, u] = light.Axes(false);
    const auto point = [&, &r = r, &u = u](float x, float y, float z) {
        Vec3 out = light.position;
        for (int i = 0; i < 3; ++i) {
            out[i] += r[i] * x + u[i] * y + f[i] * z;
        }
        return out;
    };
    // The line is as long as the light reaches, and what is before the lamp stands on it.
    const float range = float(light.range), reach = std::min(size * 8, range);
    if (light.LampType() != Light::Bulb) {
        scene.Line(light.position, point(0, 0, range), edge, 1.6f);
        scene.Dot(point(0, 0, range), edge, 3.5f);
    }
    // Around the camera the rest would only be in the way.
    if (view[2] <= 0.05f || Dot(view, view) < 9.0f * size * size) {
        return;
    }
    const IconView icon{draw, unit, light.position, f, size};
    if (light.LampType() == Light::Bulb) {
        const Vec3 top = point(0, size * 1.5f, 0), bottom = point(0, -size * 1.5f, 0);
        const float w = size * 0.75f;
        const Vec3 around[] = {point(w, 0, 0), point(0, 0, w), point(-w, 0, 0), point(0, 0, -w)};
        for (int i = 0; i < 4; ++i) {
            icon.Face(std::array{top, around[i], around[(i + 1) % 4]}, fill, edge);
            icon.Face(std::array{bottom, around[i], around[(i + 1) % 4]}, fill, edge);
        }
        return;
    }
    const auto axes = light.Axes(true);
    const auto outline = [&](float x, float y, float z, bool dots) {
        std::vector<Vec3> corners(light.IsPanel() ? 4 : dots ? 24 : 48);
        const auto along = [&](std::size_t i, float part) {
            const Vec3 &from = corners[i], &to = corners[(i + 1) % corners.size()];
            return Vec3{from[0] + (to[0] - from[0]) * part, from[1] + (to[1] - from[1]) * part, from[2] + (to[2] - from[2]) * part};
        };
        const auto length = [&](std::size_t i) {
            const Vec3 &from = corners[i], to = along(i, 1);
            return std::hypot(to[0] - from[0], to[1] - from[1], to[2] - from[2]);
        };
        for (std::size_t i = 0; i < corners.size(); ++i) {
            const float angle = 6.2831853f * (float(i) + 0.5f) / float(corners.size());
            // A panel's four corners are the ones of a circle around it.
            const float across = std::cos(angle) * x * (light.IsPanel() ? 1.4142136f : 1.0f);
            const float upward = std::sin(angle) * y * (light.IsPanel() ? 1.4142136f : 1.0f);
            corners[i] = point(0, 0, z);
            for (int k = 0; k < 3; ++k) {
                corners[i][k] += axes[0][k] * across + axes[1][k] * upward;
            }
        }
        if (!dots) {
            icon.Outline(corners, edge);
            return;
        }
        for (std::size_t i = 0; i < corners.size(); ++i) {
            const int count = light.IsPanel() ? std::max(int(length(i) / (size * 0.5f)), 1) : 1;
            for (int dot = 0; dot < count; ++dot) {
                const float part = float(dot) / float(count);
                icon.Line(along(i, part), along(i, part + size * 0.08f / length(i)), edge, 3.0f);
            }
        }
    };
    // As much larger as the icon is.
    const float x = light.Half()[0] * size / 0.3f, y = light.Half()[1] * size / 0.3f;
    const float inner = std::tan(float(light.inner) * HalfDegree), outer = std::tan(float(light.outer) * HalfDegree);
    for (const float z : {reach * 0.35f, reach}) {
        light.IsPanel() ? outline(x + z * 0.12f, y + z * 0.12f, z, false) : outline(z * outer, z * outer, z, false);
    }
    if (light.IsPanel() || light.inner != light.outer) {
        light.IsPanel() ? outline(x, y, reach, true) : outline(reach * inner, reach * inner, reach, true);
    }
    // The housing, the beam leaves it at the light's position. Only the sides that are seen are drawn,
    // each in its own shade, and the flaps before it when they are behind it.
    const float back = -size * 2.2f;
    // Its corners in a row around it.
    const float corner_x[] = {-size, size, size, -size, -size}, corner_y[] = {-size, -size, size, size, -size};
    const Vec3 middle = point(0, 0, back * 0.5f);
    const auto side = [&](const std::array<Vec3, 4>& corners, float shade) {
        Vec3 centre, out;
        for (int i = 0; i < 3; ++i) {
            centre[i] = (corners[0][i] + corners[2][i]) * 0.5f;
            out[i] = centre[i] - middle[i];
        }
        if (icon.Sees(centre, out)) {
            Vec3 tint = light.Tint();
            for (float& part : tint) {
                part *= shade;
            }
            icon.Face(corners, Color(tint, light.visible ? 160 : 70), edge);
        }
    };
    const auto flaps = [&] {
        for (int i = 0; i < 4; ++i) {
            // `along` its side of the lamp, `out` from the lamp's middle.
            const auto at = [&](float along, float out, float z) {
                return i % 2 ? point((i == 1 ? out : -out) * size, along * size, z * size)
                             : point(along * size, (i == 2 ? out : -out) * size, z * size);
            };
            const std::array flap{at(-1, 2.4f, 1.4f), at(1, 2.4f, 1.4f), at(1, 1.6f, 0.5f),
                                  at(0.65f, 1.25f, 0.15f), at(-0.65f, 1.25f, 0.15f), at(-1, 1.6f, 0.5f)};
            icon.Fill(std::array{flap[0], flap[1], flap[2], flap[5]}, fill);
            icon.Fill(std::array{flap[5], flap[2], flap[3], flap[4]}, fill);
            icon.Outline(flap, edge);
        }
    };
    const bool front = icon.Sees(light.position, f);
    if (!front) {
        flaps();
    }
    side({point(-size, -size, back), point(size, -size, back), point(size, size, back), point(-size, size, back)}, 0.25f);
    for (int i = 0; i < 4; ++i) {
        const float x0 = corner_x[i], y0 = corner_y[i], x1 = corner_x[i + 1], y1 = corner_y[i + 1];
        side({point(x0, y0, back), point(x1, y1, back), point(x1, y1, 0), point(x0, y0, 0)},
             y0 != y1 ? 0.55f : y0 > 0 ? 0.75f : 0.35f);
    }
    // Where the light comes out.
    side({point(-size, -size, 0), point(size, -size, 0), point(size, size, 0), point(-size, size, 0)}, 1.0f);
    if (front) {
        flaps();
    }
}

} // namespace

namespace PhotoPage {

void SetScene(const std::optional<Camera>& now) {
    std::scoped_lock lock{mutex};
    if (now) {
        camera = now;
    }
}

void SetDistances(std::span<const float> values, int width) {
    std::scoped_lock lock{mutex};
    distances.assign(values.begin(), values.end());
    distances_width = width;
}

Vulkan::Photo::Lighting Lighting() {
    std::scoped_lock lock{mutex};
    return page.ToLighting();
}

int WantedShutter() {
    std::scoped_lock lock{mutex};
    return page.WantedShutter();
}

std::optional<int> TakeRoll() {
    std::scoped_lock lock{mutex};
    return page.TakeRoll();
}

void Clear() {
    std::scoped_lock lock{mutex};
    camera.reset();
    distances.clear();
    distances_width = 0;
    page.Clear();
    page_open.store(false, std::memory_order_relaxed);
    lights_open.store(false, std::memory_order_relaxed);
    focus_shown.store(false, std::memory_order_relaxed);
}

void SetFont(ImFont* bold) {
    font = bold;
}

void SetPicture(float x, float y, float width, float height) {
    picture = {x, y, width, height};
}

bool HidesMenu() {
    return page_open.load(std::memory_order_relaxed);
}

bool TakePhoto() {
    std::scoped_lock lock{mutex};
    return page.TakePhoto();
}

void SetTakesPhoto(bool takes) {
    if (!takes) {
        cancels_photo.store(false);
    }
    takes_photo.store(takes, std::memory_order_relaxed);
}

void SetPhotoProgress(float progress) {
    photo_progress.store(progress, std::memory_order_relaxed);
}

void ShowPhotoNote(const char* text, int milliseconds) {
    std::scoped_lock lock{mutex};
    photo_note = text;
    photo_note_until = std::chrono::steady_clock::now() + std::chrono::milliseconds{milliseconds};
}

bool CancelsPhoto() {
    return cancels_photo.exchange(false);
}

bool ShowsLights() {
    return lights_open.load(std::memory_order_relaxed);
}

bool ShowsFocus() {
    return focus_shown.load(std::memory_order_relaxed);
}

bool ShowsHud() {
    return hud_shown.load(std::memory_order_relaxed);
}

bool Visible() {
    std::scoped_lock lock{mutex};
    return page.Open();
}

/// The way of light paint, a dot for each step of the photo. `points`: with its points and the handles
/// of the chosen one, as a pen tool shows them. What is behind something is only fainter.
void DrawPath(ImDrawList* draw, const Light& light, float unit, bool points) {
    if (!camera) {
        return;
    }
    const Path& path = light.path;
    const auto spot = [&](const Vec3& at) -> std::optional<Spot> {
        const Vec3 view = camera->ToView(at);
        return view[2] < Scene::Near ? std::nullopt : std::optional{Scene::Project(view)};
    };
    const auto faded = [](ImU32 color, const Spot& at) { return Faded(color, 0.35f + 0.65f * InFront(at)); };
    for (const auto& step : path.Steps()) {
        if (const auto at = spot(step.position)) {
            draw->AddCircleFilled({at->x, at->y}, 2.0f * unit, faded(Color(light.Tint()), *at));
        }
    }
    if (!points) {
        return;
    }
    const auto knob = [&](const Spot& at, bool round, bool chosen) {
        const float half = (chosen ? 7.0f : 6.0f) * unit;
        const ImU32 fill = faded(chosen ? Red : Black, at), edge = faded(White, at);
        const ImVec2 middle{at.x, at.y}, low{at.x - half, at.y - half}, high{at.x + half, at.y + half};
        round ? draw->AddCircleFilled(middle, half, fill) : draw->AddRectFilled(low, high, fill);
        round ? draw->AddCircle(middle, half, edge, 0, 2.0f * unit) : draw->AddRect(low, high, edge, 0.0f, 0, 2.0f * unit);
    };
    for (int i = 0; i < path.Count(); ++i) {
        const auto at = spot(path.points[i].position);
        for (const auto side : {Path::In, Path::Out}) {
            if (i != path.chosen || !path.HasHandle(i, side)) {
                continue;
            }
            if (const auto end = spot(Plus(path.points[i].position, path.Handle(i, side))); at && end) {
                draw->AddLine({at->x, at->y}, {end->x, end->y}, White, 2.0f * unit);
                knob(*end, true, path.handle == side);
            }
        }
        if (at) {
            knob(*at, false, path.chosen == Path::All || (path.chosen == i && !path.handle));
        }
    }
}

/// The heading while a path is edited: what is chosen of it.
std::string PathHeading(const Path& path) {
    if (path.chosen == Path::All) {
        return "PATH: ALL POINTS";
    }
    return "PATH: POINT " + std::to_string(path.chosen + 1) + " OF " + std::to_string(path.Count()) +
           (!path.handle ? "" : *path.handle == Path::In ? ", HANDLE IN" : ", HANDLE OUT");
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
    if (takes_photo.load(std::memory_order_relaxed)) {
        DrawPhoto(canvas);
        return;
    }
    DrawPhotoNote(canvas);
    if (page.Bare()) {
        return;
    }
    const bool lighting = page.CurrentTab() == Page::Tab::Lighting;
    if (const int at = page.Slot() >= 0 ? page.Slot() : page.Row(); lighting && at < MaxLamps && page.Slots()[at]) {
        const Light& light = *page.Slots()[at];
        DrawIcon(draw, light, scale);
        if (light.type == Light::Paint) {
            DrawPath(draw, light, scale, page.EditsPath());
        }
    }
    DrawTabs(canvas);
    const bool effects = page.CurrentTab() == Page::Tab::Effects;
    if (page.CurrentTab() == Page::Tab::Rewind) {
        DrawTimeline(canvas);
        DrawHelp(canvas);
        return;
    }
    DrawHeading(canvas, page.EditsPath() ? PathHeading(page.Slots()[page.Slot()]->path).c_str()
                        : page.Slot() >= 0 ? ("LIGHT " + std::to_string(page.Slot() + 1)).c_str()
                        : lighting       ? "LIGHTING"
                        : effects        ? "EFFECTS"
                                         : "PHOTO MODE");
    if (page.EditsPath()) {
        // The list of its buttons takes the place of the rows.
    } else if (page.Slot() >= 0) {
        DrawLight(canvas);
    } else if (lighting) {
        DrawList(canvas);
    } else if (effects) {
        DrawEffects(canvas);
    } else {
        DrawGame(canvas);
    }
    DrawHelp(canvas);
}

} // namespace PhotoPage

/// Pad thread, for every sample: `axes` left x, y, right x, y; `triggers` L2, R2.
extern "C" void gow3gpu_photo_page_input(uint32_t* buttons, uint8_t *axes, uint8_t *triggers,
                                         uint64_t time_us) {
    if (takes_photo.load(std::memory_order_relaxed)) {
        if (*buttons & Circle) {
            cancels_photo.store(true);
        }
        {
            std::scoped_lock lock{mutex};
            page.Ignore(*buttons);
        }
        *buttons = 0;
        std::fill_n(axes, 4, std::uint8_t(128));
        std::fill_n(triggers, 2, std::uint8_t(0));
        return;
    }
    Pad pad{*buttons, axes[0], axes[1], axes[2], axes[3], triggers[0], triggers[1]};
    {
        std::scoped_lock lock{mutex};
        const auto game = Game();
        page.OnPad(pad, time_us, runtime_wipeout_paused() && runtime_wipeout_photo_open(), camera, game, {PhotoRewind::Steps(), PhotoRewind::Shown()});
        hud_shown.store(game.hud, std::memory_order_relaxed);
        PhotoRewind::Want(page.Back());
        page_open.store(page.Open(), std::memory_order_relaxed);
        focus_shown.store(page.ShowsFocus(game), std::memory_order_relaxed);
        lights_open.store(page.Open() && page.CurrentTab() == Page::Tab::Lighting, std::memory_order_relaxed);
    }
    *buttons = pad.buttons;
    axes[0] = pad.left_x;
    axes[1] = pad.left_y;
    axes[2] = pad.right_x;
    axes[3] = pad.right_y;
    triggers[0] = pad.l2;
    triggers[1] = pad.r2;
}
