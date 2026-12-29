// SPDX-License-Identifier: GPL-2.0-or-later
#include "photo_rewind.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include "photo_history.h"

// src/probe.c, src/runtime_memory.c
extern "C" unsigned char* runtime_image_base(void);
extern "C" int runtime_wipeout_paused(void);
extern "C" int runtime_wipeout_photo_open(void);
extern "C" int runtime_wipeout_racing(void);
extern "C" void runtime_wipeout_restart_photo(void);
extern "C" int runtime_memory_mapping(uintptr_t address, uintptr_t* start, uintptr_t* end);

namespace PhotoRewind {
namespace {

using Clock = std::chrono::steady_clock;

std::atomic<int> steps{0}, shown{0}, wanted{0};

template <typename T>
T Read(std::uintptr_t at) {
    T value;
    std::memcpy(&value, reinterpret_cast<const void*>(at), sizeof(T));
    return value;
}

/// Finds what makes up a moment of the race, a part of the game's heap in each frame. The game's
/// objects have their class's table at +0 and the name of their source file at +0x58.
class Finder {
public:
    /// True when the whole heap has been looked through; `Take` has the result then.
    bool Look() {
        const std::uintptr_t particles = Read<std::uintptr_t>(Image(0x10fd7e8));
        std::uintptr_t start, end;
        if (!particles || !runtime_memory_mapping(particles, &start, &end)) {
            Restart();
            return false;
        }
        if (start != heap_start || end != heap_end) {
            Restart();
            heap_start = at = start;
            heap_end = end;
        }
        const std::uintptr_t stop = std::min(at + PartBytes, heap_end);
        for (; at + 0x80 <= stop; at += 16) {
            if (const auto table = Read<std::uintptr_t>(at); InImage(table)) {
                if (const auto name = Read<std::uintptr_t>(at + 0x58); InImage(name)) {
                    if (const Kind kind = KindOf(name); kind != Kind::None) {
                        found.push_back(at);
                        Finish(at);
                        object = {at, kind};
                    }
                }
            }
        }
        if (at + 0x80 + 16 <= heap_end) {
            return false;
        }
        Finish(heap_end);
        AddPools(particles);
        return true;
    }
    Watch Take() {
        Watch out = std::move(watch);
        objects = std::move(found);
        parts.clear();
        Restart();
        return out;
    }
    /// The game places the parts of a ship only when it draws them, so what the race's steps hold of
    /// ships that were out of sight is old. Has the game place them all again.
    void PlaceShips() {
        if (parts.empty()) {
            FindParts();
        }
        for (const std::uintptr_t part : parts) {
            constexpr std::uint32_t ToPlace = 0x1000; // tested and cleared at 0x78be40
            const auto flags = Read<std::uint32_t>(part + 0x60) | ToPlace;
            std::memcpy(reinterpret_cast<void*>(part + 0x60), &flags, sizeof(flags));
        }
    }
    /// Another race: other ships.
    void Forget() {
        Restart();
        objects.clear();
        parts.clear();
    }
    void Restart() {
        found.clear();
        watch = {};
        object = {};
        heap_start = heap_end = at = 0;
    }

private:
    static constexpr std::uintptr_t PartBytes = 1 << 20;
    enum class Kind { None, Other, Node, Large };
    struct Object {
        std::uintptr_t at = 0;
        Kind kind = Kind::None;
    };

    /// Everything below the eight ships that has been placed before.
    void FindParts() {
        const auto race = Read<std::uintptr_t>(Image(0xa78e98));
        if (!race || objects.empty()) {
            return;
        }
        const std::unordered_set<std::uintptr_t> known(objects.begin(), objects.end());
        const auto ships = Read<std::array<std::uintptr_t, 8>>(race + 0x17888);
        const auto is_ship = [&](std::uintptr_t at) { return std::ranges::find(ships, at) != ships.end(); };
        for (const std::uintptr_t object : objects) {
            std::uintptr_t up = object;
            for (int depth = 0; depth < 40 && known.contains(up) && !is_ship(up); ++depth) {
                up = Read<std::uintptr_t>(up + 0x10);
            }
            if (up != object && known.contains(up) && is_ship(up) && Read<std::uintptr_t>(object + 0x68)) {
                parts.push_back(object);
            }
        }
    }

    static std::uintptr_t Image(std::uintptr_t offset) {
        return reinterpret_cast<std::uintptr_t>(runtime_image_base()) + offset;
    }
    /// The program's constants and data.
    static bool InImage(std::uintptr_t address) {
        return address >= Image(0x840000) && address < Image(0x121b000);
    }
    [[nodiscard]] bool InHeap(std::uintptr_t address, std::uintptr_t size) const {
        return address >= heap_start && address + size <= heap_end && !(address & 15);
    }

    Kind KindOf(std::uintptr_t name) {
        const auto [found, fresh] = kinds.try_emplace(name, Kind::None);
        if (fresh) {
            char text[160];
            std::memcpy(text, reinterpret_cast<const void*>(name), sizeof(text));
            const std::string_view file{text, strnlen(text, sizeof(text))};
            if (file.size() > 6 && file[1] == ':' && file.ends_with(".cpp")) {
                found->second = file.contains("Backend") || file.contains("WOShips") ? Kind::Large : Kind::Node;
                // Menus, the photo camera and what belongs to the machine stay in the present.
                for (const char* other : {"Frontend", "Item", "Screen", "Camera", "Viewport", "Texture",
                                          "Sound", "Pad.cpp", "Root", "Network", "Plugin"}) {
                    if (file.contains(other)) {
                        found->second = Kind::Other;
                    }
                }
            }
        }
        return found->second;
    }

    /// The last object found ends where the next one starts, at the latest.
    void Finish(std::uintptr_t next) {
        if (object.kind == Kind::Node || object.kind == Kind::Large) {
            const std::uintptr_t size =
                std::min<std::uintptr_t>(next - object.at, object.kind == Kind::Large ? 0xd000 : 0x400);
            // Without the object's links and what the drawing notes in it.
            constexpr std::uintptr_t parts[][2] = {{0x60, 0x68}, {0x70, 0x80}, {0x88, 0x134}, {0x140, 0xd000}};
            for (const auto& [from, to] : parts) {
                if (from < size) {
                    watch.Add(object.at + from, std::min(to, size) - from);
                }
            }
            // Its place in the world, and that in its parent.
            if (const auto world = Read<std::uintptr_t>(object.at + 0x68); InHeap(world, 64)) {
                watch.Add(world, 64);
            }
            if (const auto local = Read<std::uintptr_t>(object.at + 0x78); InHeap(local, 0xc0)) {
                watch.Add(local + 0x80, 64);
            }
        }
        object = {};
    }

    /// Smoke, sparks and trails are in stores of their own.
    void AddPools(std::uintptr_t particles) {
        const auto add = [this](std::uintptr_t store, std::uintptr_t size) {
            if (InHeap(store & ~std::uintptr_t(15), size + 16)) {
                watch.Add(store, size);
            }
        };
        add(particles, 0x4d08);
        add(Read<std::uintptr_t>(Image(0x10fd7f8)), 0x1c8000);
        add(Read<std::uintptr_t>(particles + 0xb0), 0x500 * 0x260);
        add(Read<std::uintptr_t>(particles + 0xc0), 0x80 * 0xb0);
        if (const auto handles = Read<std::uintptr_t>(particles + 0x4d00); InHeap(handles & ~std::uintptr_t(15), 32)) {
            add(Read<std::uintptr_t>(handles), 0x500 * 16);
        }
        if (const auto trails = Read<std::uintptr_t>(Image(0x11055e8)); InHeap(trails & ~std::uintptr_t(15), 0x90)) {
            add(Read<std::uintptr_t>(trails + 0x78), 0x13680);
        }
    }

    Watch watch;
    Object object;
    std::uintptr_t heap_start = 0, heap_end = 0, at = 0;
    std::vector<std::uintptr_t> found, objects; ///< in this look, and in the last whole one
    std::vector<std::uintptr_t> parts;          ///< of the ships
    std::unordered_map<std::uintptr_t, Kind> kinds;
};

History history{MaxSteps};
Finder finder;
Clock::time_point last_frame, last_step;
bool was_paused = true;

void Remember(Clock::time_point now) {
    history.Record();
    steps.store(history.Steps());
    last_step = now;
    // GOW3_FRAME_STATS=1: what this costs the race.
    static const bool stats = std::getenv("GOW3_FRAME_STATS") != nullptr;
    if (stats) {
        static double sum = 0, most = 0;
        static int count = 0;
        const double ms = std::chrono::duration<double, std::milli>(Clock::now() - now).count();
        sum += ms;
        most = std::max(most, ms);
        if (++count == 100) {
            std::printf("Rewind: a step takes %.2f ms, at most %.2f; %zu KB for %d steps\n", sum / count, most,
                        history.Bytes() / 1024, history.Steps());
            sum = most = 0;
            count = 0;
        }
    }
}

} // namespace

void OnFrame() {
    static const bool off = [] {
        const char* value = std::getenv("GOW3_PHOTO_REWIND");
        return value && value[0] == '0';
    }();
    const int racing = runtime_wipeout_racing(); // -1: not this game
    if (off || racing < 0) {
        return;
    }
    const auto now = Clock::now();
    const bool paused = runtime_wipeout_paused() != 0;
    const bool photo = paused && runtime_wipeout_photo_open() != 0;
    const int back = photo ? std::min(wanted.load(), history.Steps()) : 0;
    if (back != history.Shown()) {
        history.Show(back);
        finder.PlaceShips();
        shown.store(back);
        if (photo) {
            runtime_wipeout_restart_photo();
        }
    }
    if (paused) {
        if (!was_paused) {
            Remember(now); // the present that the photo leaves and returns to
        }
    } else if (!racing || now - last_frame > std::chrono::milliseconds{700}) {
        // No race, or another one has been loaded.
        if (history.Steps()) {
            history.Clear();
            finder.Forget();
            steps.store(0);
        }
    } else {
        if (finder.Look()) {
            history.Set(finder.Take());
        }
        if (now - last_step >= std::chrono::milliseconds{1000 / StepsPerSecond - 8}) {
            Remember(now);
        }
    }
    was_paused = paused;
    last_frame = now;
}

int Steps() {
    return steps.load();
}
int Shown() {
    return shown.load();
}
void Want(int back) {
    wanted.store(back);
}

} // namespace PhotoRewind
