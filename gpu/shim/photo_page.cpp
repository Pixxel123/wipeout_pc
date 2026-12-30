// SPDX-License-Identifier: GPL-2.0-or-later
#include "photo_game.h"
#include "photo_page.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <iterator>
#include <mutex>
#include <optional>
#include <span>
#include <string>
#include <utility>

#include "imgui.h"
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
    return game;
}

std::mutex mutex;
Page page;                    // all under mutex
bool photo_open = false;
std::atomic<bool> page_open{false}, hud_shown{true}; // read for every draw
std::atomic<bool> takes_photo{false}, cancels_photo{false};
std::atomic<float> photo_progress{0};
const char* photo_note = nullptr; // both under mutex
std::chrono::steady_clock::time_point photo_note_until;
std::optional<Camera> camera; // the last one: a frame without a camera keeps it

struct Picture {
    float x = 0, y = 0, width = 0, height = 0;
} picture; // present thread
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
};

// Where the game's own list is.
constexpr float ListLeft = 31, Values = 384, ListRight = 569, FirstRow = 125.5f, Pitch = 33.3f;

struct Row {
    std::string name, value;
    float level = -1.0f; ///< 0 to 1: a bar
    bool less = true, more = true; ///< there is a value on that side
    bool wraps = false;            ///< from the end back to the start
    bool enabled = true;
};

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
    c.Arrows(361, y, row.enabled && row.less && (row.wraps || row.level != 0.0f),
             row.enabled && row.more && (row.wraps || row.level < 1.0f));
    const float right = selected ? ListRight + 40 : ListRight;
    if (row.level < 0.0f || !row.enabled) {
        c.Bar(Values, right, y, 18, color);
    } else {
        c.Level(Values, right, y, row.level, color);
    }
    c.Text(Values + 8, y, text, row.value.c_str(), 18);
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

void DrawGame(const Canvas& c) {
    const GameSettings game = Game();
    char roll[16];
    const int degrees = page.ShownRoll(camera);
    std::snprintf(roll, sizeof(roll), "%d°", degrees);
    const auto percent = [](const char* name, int value) {
        return Row{.name = name, .value = Percent(value), .level = float(value) / 100};
    };
    // As the game orders them: HUD DISPLAY starts with OFF, the others with ON.
    const auto choice = [](const char* name, bool on, bool first) {
        return Row{.name = name, .value = on ? "ON" : "OFF", .less = on != first, .more = on == first};
    };
    static constexpr const char* cameras[] = {"CLOSE", "TRACK", "INTERNAL"};
    static_assert(std::size(cameras) == GameSettings::Kinds);
    const Row rows[] = {
        {.name = "CAMERA", .value = cameras[game.camera],
         .less = game.camera > 0, .more = game.camera + 1 < GameSettings::Kinds},
        choice("HUD DISPLAY", game.hud, false),
        percent("EXPOSURE", game.exposure),
        choice("MOTION BLUR", game.motion_blur, true),
        percent("SHUTTER SPEED", game.shutter),
        choice("DEPTH OF FIELD", game.depth_of_field, true),
        percent("APERTURE", game.aperture),
        percent("FOCUS", game.focus),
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
                                    {"RESET CAMERA", L3},         {"SELECT SHIP", L1, R1}};
    // The track camera stays in its place, the internal one in its ship.
    const int kind = Game().camera;
    std::span<const Help> rows = std::span<const Help>(game).subspan(kind == GameSettings::Close   ? 0
                                                                     : kind == GameSettings::Track ? 2
                                                                                                   : 5);
    DrawButton(c, 826, 672, Cross);
    c.Text(845, 672, White, "TAKE PHOTO", 24);
    DrawButton(c, 1031, 672, Triangle);
    c.Text(1050, 672, White, "HIDE UI", 24);
    DrawButton(c, 1168, 672, Circle);
    c.Text(1189, 672, White, "BACK", 24);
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

/// While a photo is taken: how much of it is done, as a row of the menu.
void DrawPhoto(const Canvas& c) {
    constexpr float Left = 390, Right = 890, Line = 640;
    c.Level(Left, Right, Line, photo_progress.load(std::memory_order_relaxed), Red);
    c.Text(Left + 12, Line, White, "TAKING PHOTO", 18);
    DrawButton(c, 603, 672, Circle);
    c.Text(622, 672, White, "CANCEL", 24);
}

/// In the corner the page leaves free.
void DrawPhotoNote(const Canvas& c) {
    if (!photo_note || std::chrono::steady_clock::now() > photo_note_until) {
        return;
    }
    const float width = c.Width(photo_note, 18);
    c.Bar(1240 - width - 36, 1240, 58, 18, Red);
    c.Text(1240 - width - 24, 58, White, photo_note, 18);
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

std::optional<int> TakeRoll() {
    static std::optional<int> taken;
    std::scoped_lock lock{mutex};
    const auto wanted = page.WantedRoll();
    return std::exchange(taken, wanted) == wanted ? std::nullopt : wanted;
}

void Clear() {
    std::scoped_lock lock{mutex};
    camera.reset();
    page.Clear();
    page_open.store(false, std::memory_order_relaxed);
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

bool ShowsHud() {
    return hud_shown.load(std::memory_order_relaxed);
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
    if (takes_photo.load(std::memory_order_relaxed)) {
        DrawPhoto(canvas);
        return;
    }
    DrawPhotoNote(canvas);
    if (page.Bare()) {
        return;
    }
    DrawHeading(canvas, "PHOTO MODE");
    DrawGame(canvas);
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
        page.OnPad(pad, time_us, photo_open, camera, game);
        hud_shown.store(game.hud, std::memory_order_relaxed);
        page_open.store(page.Open(), std::memory_order_relaxed);
    }
    *buttons = pad.buttons;
    axes[0] = pad.left_x;
    axes[1] = pad.left_y;
    axes[2] = pad.right_x;
    axes[3] = pad.right_y;
    triggers[0] = pad.l2;
    triggers[1] = pad.r2;
}
