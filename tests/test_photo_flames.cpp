// SPDX-License-Identifier: GPL-2.0-or-later
// The flames of the ships in photo mode's blended picture, in a made-up memory of the game.
#undef NDEBUG
#include <array>
#include <cassert>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <vector>

#include "photo_flames.h"
#include "photo_memory.h"

namespace {
constexpr std::size_t Size = 0x1200000, Table = 0x1100000, Rows = 16;
std::vector<unsigned char> image(Size), heap(0x40000);
std::size_t used = 16;
float moment = 0.0f;

std::uintptr_t Take(std::size_t bytes) {
    used += bytes;
    return reinterpret_cast<std::uintptr_t>(heap.data()) + used - bytes;
}
template <typename T>
void Put(std::uintptr_t at, const T& value) {
    std::memcpy(reinterpret_cast<void*>(at), &value, sizeof(T));
}
using Matrix = std::array<float, 16>;
Matrix Moved(float x, float y, float z) {
    return {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, x, y, z, 1};
}
std::uintptr_t Object(std::uintptr_t kind, std::uintptr_t parent) {
    const std::uintptr_t object = Take(0x100);
    Put(object, PhotoMemory::Image(kind));
    Put(object + 0x10, parent);
    Put(object + 0x18, PhotoMemory::Read<std::uintptr_t>(parent + 0x20));
    Put(parent + 0x20, object);
    return object;
}
int rows = 0;
std::uintptr_t DrawnPart(std::uintptr_t ship, const Matrix& movement) {
    const std::uintptr_t row = PhotoMemory::Image(Table) + std::uintptr_t(rows++) * 0x360;
    Put(row + 0x114, std::uint8_t(1));
    Put(row + 0x306, std::uint8_t(1));
    Put(row + 0x2a0, Object(0x994b50, ship));
    Put(row + 0x320, movement);
    return row + 0x320;
}
struct Ship {
    std::uintptr_t glow, still, flare, trail;
};
Ship AddShip(int number, std::uintptr_t race, float speed) {
    const std::uintptr_t ship = Take(0x100);
    Put(race + 0x17888 + std::uintptr_t(number) * 8, ship);
    Ship out{};
    DrawnPart(ship, Moved(-speed, 0, 0));
    out.still = DrawnPart(ship, Moved(0, 0, 0));
    out.glow = DrawnPart(ship, Moved(1, 5, -3));
    out.flare = Take(0x40);
    Put(out.flare, Moved(100, 0, 0));
    Put(Object(0x9944b0, ship) + 0x68, out.flare);
    out.trail = Take(0x1210);
    for (std::uintptr_t i = 0; i < 55; ++i) {
        Put(out.trail + 0x30 + i * 0x50, std::array{100.0f - float(i), 0.0f, 0.0f, 1.0f});
    }
    Put(Object(0x9956d0, Object(0x994b50, ship)) + 0x80, out.trail);
    return out;
}
void Frame(float next) {
    PhotoFlames::PutBack();
    moment = next;
    PhotoFlames::Follow();
}
bool At(std::uintptr_t at, float x) {
    return std::abs(PhotoMemory::Read<float>(at) - x) < 1e-3f;
}
bool At(const Ship& ship, float moved) {
    return At(ship.flare + 48, 100 + moved) && At(ship.trail + 0x30, 100 + moved) &&
           At(ship.trail + 0x30 + 54 * 0x50, 46 + moved) && At(ship.trail + 0x3c, 1);
}
} // namespace

extern "C" unsigned char* runtime_image_base(void) {
    return image.data();
}
extern "C" std::uint64_t runtime_image_size(void) {
    return image.size();
}
extern "C" int runtime_memory_mapping(std::uintptr_t, std::uintptr_t*, std::uintptr_t*) {
    return 0;
}
extern "C" float runtime_wipeout_photo_moment(void) {
    return moment;
}

int main() {
    using PhotoMemory::Image;
    Frame(0); // no race
    const std::uintptr_t race = Take(0x17900);
    Put(Image(0xa78e98), race);
    Put(Image(0x627ba3), std::array<unsigned char, 3>{0x4c, 0x8d, 0x35});
    Put(Image(0x627ba6), std::int32_t(Table - 0x627baa));
    Put(Image(0x626604), std::array<unsigned char, 2>{0x48, 0x3d});
    Put(Image(0x626606), std::uint32_t(Rows));
    const Ship one = AddShip(0, race, 2), other = AddShip(5, race, 1);

    // Each ship's own way, from the first frame on, and everything back where it was afterwards.
    Frame(0);
    assert(At(one, 0) && At(other, 0));
    for (int picture = 0; picture < 2; ++picture) {
        for (float t = 0.5f; t < 8.0f; t += 0.5f) {
            Frame(t);
            assert(At(one, -2 * t) && At(other, -t));
        }
        if (picture) {
            Frame(0);
            assert(At(one, 0) && At(other, 0));
        }
    }
    // The glow in the engine stays in the ship, and what does not move is left alone.
    assert(At(one.glow + 48, -2) && At(one.glow + 52, 0) && At(other.glow + 48, -1) && At(one.still + 48, 0));
    // A table that is not where it should be.
    Put(Image(0x626606), std::uint32_t(Size));
    Frame(1);
    assert(At(one, 0));
    std::puts("photo flames: ok");
}
