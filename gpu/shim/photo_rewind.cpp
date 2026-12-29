// SPDX-License-Identifier: GPL-2.0-or-later
#include "photo_rewind.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <iterator>
#include <optional>
#include <set>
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
extern "C" void runtime_wipeout_show_live(void);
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
            heap_start = start;
            heap_end = end;
            Restart();
        }
        const std::uintptr_t stop = std::min(at + PartBytes, heap_end);
        for (; at + 0x80 <= stop; at += 16) {
            if (const auto table = Read<std::uintptr_t>(at); InImage(table)) {
                if (const auto name = Read<std::uintptr_t>(at + 0x58); InImage(name)) {
                    if (const Kind kind = KindOf(name); kind != Kind::None) {
                        Finish(at);
                        found.push_back({.at = at, .table = table, .block = Read<std::uintptr_t>(at - 8)});
                        last = kind;
                    }
                }
            }
        }
        if (at + 0x80 + 16 <= heap_end) {
            return false;
        }
        Finish(heap_end);
        watch.Add(Image(0x1100e90), 4); // the time of the particles
        watch.Add(Image(0xa8b230), 4);  // the race's frames
        AddPools(particles);
        std::unordered_set<std::uintptr_t> known;
        for (const Object& object : found) {
            known.insert(object.at);
        }
        AddPlaces();
        AddMovement(known);
        AddOwned(std::move(known));
        return true;
    }
    /// Watches what was found from now on.
    void Update(History& history) {
        std::unordered_map<std::uintptr_t, const Object*> before;
        std::unordered_set<std::uintptr_t> places;
        for (const Object& object : objects) {
            before.emplace(object.at, &object);
            places.insert({object.world, object.local});
        }
        history.Set(watch);
        // Memory is used again: what is new has no past, whatever was there before.
        for (const Object& object : found) {
            const auto same = before.find(object.at);
            if (same == before.end() || same->second->table != object.table ||
                same->second->block >> 4 != object.block >> 4) {
                history.ForgetPast(object.at, object.size);
            }
            if (object.world && !places.contains(object.world)) {
                history.ForgetPast(object.world, 64);
            }
            if (object.local && !places.contains(object.local)) {
                history.ForgetPast(object.local + 0x80, 64);
            }
        }
        std::unordered_map<std::uintptr_t, std::uintptr_t> blocks;
        for (const Owned& data : owned) {
            blocks.emplace(data.at, data.block >> 4);
        }
        for (const Owned& data : found_owned) {
            if (const auto same = blocks.find(data.at); same == blocks.end() || same->second != data.block >> 4) {
                history.ForgetPast(data.at, data.size);
            }
        }
        objects = std::move(found);
        owned = std::move(found_owned);
        parts.clear();
        Restart();
    }
    /// What the game has removed since stays as it is: its memory may be used for something else.
    void DropGone(History& history) {
        std::vector<std::uintptr_t> old;
        std::unordered_set<std::uintptr_t> used; // parts can share the place of what they are on
        const Places places = FindPlaces();
        std::erase_if(objects, [&](Object& object) {
            // Removed objects can look whole for a while, but their place is given back.
            const bool gone = !object.IsThere() || (object.local && !places.InUse(object.local));
            const auto check = [&](std::uintptr_t& place, std::uintptr_t link, std::uintptr_t matrix) {
                if (place && (gone || !places.InUse(place) || Read<std::uintptr_t>(object.at + link) != place)) {
                    old.push_back(place + matrix);
                    place = 0;
                } else if (place) {
                    used.insert(place + matrix);
                }
            };
            check(object.world, 0x68, 0);
            check(object.local, 0x78, 0x80);
            if (gone) {
                history.Drop(object.at, object.size);
                parts.clear();
            }
            return gone;
        });
        std::erase_if(owned, [&](const Owned& data) {
            const bool gone = !data.IsThere();
            if (gone) {
                history.Drop(data.at, data.size);
            }
            return gone;
        });
        for (const std::uintptr_t matrix : old) {
            if (!used.contains(matrix)) {
                history.Drop(matrix, 64);
            }
        }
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
    /// The race has gone on, and with it what the ships are made of.
    void ForgetParts() {
        parts.clear();
    }
    /// Another race: other ships.
    void Forget() {
        Restart();
        objects.clear();
        owned.clear();
        parts.clear();
    }
    void Restart() {
        found.clear();
        found_owned.clear();
        pools.clear();
        watch = {};
        last = Kind::None;
        at = heap_start + 16; // the size of a block is before it
    }

private:
    static constexpr std::uintptr_t PartBytes = 1 << 20;
    enum class Kind { None, Other, Clock, Node, Large, Owner };
    struct Object {
        std::uintptr_t at;
        std::uintptr_t table, block; ///< its class, and the size of its block of the heap with some flags or 0
        std::uintptr_t size = 0, world = 0, local = 0; ///< what is watched of it, 0 for nothing
        bool owner = false;                            ///< the data it points to is watched, too
        [[nodiscard]] bool IsThere() const {
            return Read<std::uintptr_t>(at) == table && (!block || Read<std::uintptr_t>(at - 8) >> 4 == block >> 4);
        }
    };

    /// A block of the heap that an object of the race points to, and that has no name itself: the
    /// movement of a ship, which the camera follows, is in one.
    struct Owned {
        std::uintptr_t at, size, block;
        std::uintptr_t link; ///< where its owner points to it
        [[nodiscard]] bool IsThere() const {
            return Read<std::uintptr_t>(link) == at && Read<std::uintptr_t>(at - 8) >> 4 == block >> 4;
        }
    };

    /// The game's store of places in the world: blocks of 64 with a list of the free ones (0x78c110),
    /// each of which starts with the address of the next. Empty blocks go back to the heap.
    struct Places {
        static constexpr std::uintptr_t Bytes = 0x4000, FirstFree = Bytes, NextBlock = Bytes + 0x10;
        std::set<std::uintptr_t> blocks;
        std::unordered_set<std::uintptr_t> free;
        [[nodiscard]] bool InUse(std::uintptr_t place) const {
            const auto after = blocks.upper_bound(place);
            if (after == blocks.begin()) {
                return false;
            }
            const std::uintptr_t offset = place - *std::prev(after);
            return offset < Bytes && offset % 0x100 == 0 && !free.contains(place);
        }
    };
    [[nodiscard]] Places FindPlaces() const {
        Places places;
        auto block = Read<std::uintptr_t>(Image(0x11adc60));
        while (InHeap(block, Places::NextBlock + 8) && places.blocks.insert(block).second) {
            auto place = Read<std::uintptr_t>(block + Places::FirstFree);
            while (place >= block && place < block + Places::Bytes && places.free.insert(place).second) {
                place = Read<std::uintptr_t>(place);
            }
            block = Read<std::uintptr_t>(block + Places::NextBlock);
        }
        return places;
    }

    /// Everything below the eight ships that has been placed before.
    void FindParts() {
        const auto race = Read<std::uintptr_t>(Image(0xa78e98));
        if (!race || objects.empty()) {
            return;
        }
        std::unordered_set<std::uintptr_t> known;
        for (const Object& object : objects) {
            known.insert(object.at);
        }
        const auto ships = Read<std::array<std::uintptr_t, 8>>(race + 0x17888);
        const auto is_ship = [&](std::uintptr_t at) { return std::ranges::find(ships, at) != ships.end(); };
        for (const Object& object : objects) {
            std::uintptr_t up = object.at;
            for (int depth = 0; depth < 40 && known.contains(up) && !is_ship(up); ++depth) {
                up = Read<std::uintptr_t>(up + 0x10);
            }
            if (up != object.at && known.contains(up) && is_ship(up) && Read<std::uintptr_t>(object.at + 0x68)) {
                parts.push_back(object.at);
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
                // Those whose own data shows. That of the computer's pilots and of the pad does not.
                if (file.contains("\\Ships\\") || file.contains("\\Weapons\\") || file.contains("WOShips")) {
                    found->second = file.contains("AIManager") || file.contains("Player") ? Kind::Large : Kind::Owner;
                }
                // Menus, the photo camera and what belongs to the machine stay in the present.
                for (const char* other : {"Frontend", "Container", "Item", "Screen", "Camera", "Viewport", "Texture",
                                          "Sound", "Pad.cpp", "Root", "Network", "Plugin"}) {
                    if (file.contains(other)) {
                        found->second = Kind::Other;
                    }
                }
                if (file.ends_with("BackendRoot.cpp")) {
                    found->second = Kind::Clock;
                }
            }
        }
        return found->second;
    }

    /// The bytes of the heap's block that starts here, 0 for no block. The size of the block with
    /// what the heap keeps itself is at -8, with 2 while in use, and 1 while the one before it is.
    /// Its last 8 bytes, a check of the heap, are in the size but not the object's.
    [[nodiscard]] std::uintptr_t Room(std::uintptr_t at) const {
        const auto head = Read<std::uintptr_t>(at - 8), block = head & ~std::uintptr_t(15);
        const bool used = (head & 2) && block >= 0x20 && block < heap_end - at && (Read<std::uintptr_t>(at - 8 + block) & 1);
        return used ? block - 16 : 0;
    }

    /// The last object found ends with its block of the heap, or where the next one starts.
    void Finish(std::uintptr_t next) {
        if (last >= Kind::Node) {
            Object& object = found.back();
            const std::uintptr_t most = last >= Kind::Large ? 0xd000 : 0x400;
            object.size = std::min(next - object.at, most);
            object.owner = last == Kind::Owner;
            if (const std::uintptr_t room = Room(object.at)) {
                object.size = std::min(object.size, room);
            } else { // in an array
                object.block = 0;
                object.size = next - object.at <= most ? object.size : 0;
            }
            // Without the object's links and what the drawing notes in it.
            constexpr std::uintptr_t parts[][2] = {{0x60, 0x68}, {0x70, 0x80}, {0x88, 0x134}, {0x140, 0xd000}};
            for (const auto& [from, to] : parts) {
                if (from < object.size) {
                    watch.Add(object.at + from, std::min(to, object.size) - from);
                }
            }
        }
        if (last == Kind::Clock) { // the time of the animations, in frames and seconds
            found.back().size = 0x7c;
            watch.Add(found.back().at + 0x74, 8);
        }
        last = Kind::None;
    }

    /// The objects' places in the world, and those in their parents.
    void AddPlaces() {
        const Places places = FindPlaces();
        for (Object& object : found) {
            if (!object.size) {
                continue;
            }
            if (const auto world = Read<std::uintptr_t>(object.at + 0x68); places.InUse(world)) {
                watch.Add(object.world = world, 64);
            }
            if (const auto local = Read<std::uintptr_t>(object.at + 0x78); places.InUse(local)) {
                object.local = local;
                watch.Add(local + 0x80, 64);
            }
        }
    }

    /// How far the objects moved in a frame, for the photo's motion blur: at +0x310 in their rows of
    /// the table of what is drawn. A patch can move and enlarge the table, so its code is read.
    void AddMovement(const std::unordered_set<std::uintptr_t>& known) {
        constexpr std::uintptr_t Row = 0x360;
        if (Read<std::uint32_t>(Image(0x627ba2)) >> 8 != 0x358d4c || // lea table(%rip), %r14
            Read<std::uint16_t>(Image(0x626604)) != 0x3d48) {        // cmp $rows, %rax
            return;
        }
        const std::uintptr_t table = Image(0x627baa) + std::intptr_t(Read<std::int32_t>(Image(0x627ba6)));
        const std::uintptr_t size = Read<std::uint32_t>(Image(0x626606)) * Row;
        std::uintptr_t start, end;
        if (!runtime_memory_mapping(table, &start, &end) || size > end - table) {
            return;
        }
        for (std::uintptr_t row = table; row < table + size; row += Row) {
            if (Read<std::uint8_t>(row + 0x114) && known.contains(Read<std::uintptr_t>(row + 0x2a0))) {
                watch.Add(row + 0x310, 0x50);
            }
        }
    }

    void AddOwned(std::unordered_set<std::uintptr_t> known) {
        const auto in_pool = [this](std::uintptr_t data) {
            return std::ranges::any_of(pools, [&](const auto& pool) { return data >= pool.first && data < pool.second; });
        };
        for (const Object& object : found) {
            if (!object.owner) {
                continue;
            }
            for (std::uintptr_t link = object.at + 0x88; link + 8 <= object.at + object.size; link += 8) {
                const auto data = Read<std::uintptr_t>(link);
                if (!InHeap(data, 16) || data < heap_start + 16 || in_pool(data) || known.contains(data)) {
                    continue;
                }
                const std::uintptr_t room = Room(data);
                if (room && room <= 0x4000) { // larger ones are models and the like
                    known.insert(data);
                    found_owned.push_back({data, room, Read<std::uintptr_t>(data - 8), link});
                    watch.Add(data, room);
                }
            }
        }
    }

    /// Smoke, sparks and trails are in stores of their own.
    void AddPools(std::uintptr_t particles) {
        const auto add = [this](std::uintptr_t store, std::uintptr_t size) {
            if (InHeap(store & ~std::uintptr_t(15), size + 16)) {
                // One block of the heap, or many in a row.
                const std::uintptr_t end = store + size;
                pools.emplace_back(store, end);
                while (store < end) {
                    const std::uintptr_t room = Room(store), rest = end - store;
                    watch.Add(store, room ? std::min(rest, room) : rest, true);
                    store += room ? room + 16 : rest;
                }
            }
        };
        add(particles + 0x98, 0x4d08 - 0x98); // without its links as an object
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
    Kind last = Kind::None; ///< of the last object found
    std::uintptr_t heap_start = 0, heap_end = 0, at = 0;
    std::vector<Owned> found_owned, owned;
    std::vector<std::pair<std::uintptr_t, std::uintptr_t>> pools; ///< of the particles, from and to
    std::vector<Object> found, objects; ///< in this look, and in the last whole one
    std::vector<std::uintptr_t> parts;          ///< of the ships
    std::unordered_map<std::uintptr_t, Kind> kinds;
};

History history{MaxSteps};
Finder finder;
Clock::time_point last_frame, last_step, last_move;
std::atomic<bool> moving{false}; ///< the photo shows single frames
/// This long after the last move the photo is blended again, with its motion blur.
constexpr std::chrono::seconds Rest{2};
bool was_paused = true;
std::atomic<bool> wants_hold{false};
bool held = false;

void Remember(Clock::time_point now, bool all) {
    history.Record(all);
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
        finder.DropGone(history);
        history.Show(back);
        finder.PlaceShips();
        shown.store(back);
        last_move = now;
        moving = photo;
    } else if (moving && now - last_move > Rest) {
        moving = false;
        if (photo) {
            runtime_wipeout_restart_photo(); // all of its frames in full quality
        }
    }
    const bool hold = photo && wants_hold;
    if (photo && (moving || hold)) {
        runtime_wipeout_show_live(); // every frame: the game starts blending when its camera stands still
    } else if (photo && held) {
        runtime_wipeout_restart_photo();
    }
    held = hold;
    if (paused) {
        if (!was_paused) {
            finder.ForgetParts();
            Remember(now, true); // the present that the photo leaves and returns to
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
            finder.Update(history);
        }
        if (now - last_step >= std::chrono::milliseconds{1000 / StepsPerSecond - 8}) {
            Remember(now, false);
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
bool Moving() {
    return moving.load();
}
void Settle() {
    moving.store(false);
}
void Hold(bool hold) {
    wants_hold.store(hold);
}
void Want(int back) {
    wanted.store(back);
}

} // namespace PhotoRewind
