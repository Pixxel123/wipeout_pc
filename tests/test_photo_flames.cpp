// SPDX-License-Identifier: GPL-2.0-or-later
// The flames of the ships in photo mode's blended picture, in a made-up memory of the game.
#undef NDEBUG
#include <array>
#include <cassert>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <utility>
#include <vector>

#include "photo_flames.h"
#include "photo_memory.h"

namespace {
constexpr std::size_t Size = 0x1220000, Table = 0x1100000, Rows = 16;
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
/// A turn of `angle` around the upright axis of the world, then the way.
Matrix Turned(float angle, float x, float y, float z) {
    const float c = std::cos(angle), s = std::sin(angle);
    return {c, 0, -s, 0, 0, 1, 0, 0, s, 0, c, 0, x, y, z, 1};
}
struct Ship {
    std::uintptr_t object, hull, glow, still, flare, trail;
};
Ship AddShip(int number, std::uintptr_t race, const Matrix& movement) {
    const std::uintptr_t ship = Take(0x100), place = Take(0x40);
    Put(place, Moved(100, 0, 0));
    Put(ship + 0x68, place);
    Put(race + 0x17888 + std::uintptr_t(number) * 8, ship);
    Ship out{};
    out.object = ship;
    out.hull = DrawnPart(ship, movement);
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
/// Where the game draws what is at `from`, by the movement at `at`: as at 0x627c0b.
std::array<float, 3> Drawn(std::uintptr_t at, const std::array<float, 3>& from) {
    const auto m = PhotoMemory::Read<Matrix>(at);
    std::array<float, 3> to;
    for (std::size_t j = 0; j < 3; ++j) {
        to[j] = from[j] * (1 - moment) +
                moment * (from[0] * m[j] + from[1] * m[4 + j] + from[2] * m[8 + j] + m[12 + j]);
    }
    return to;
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
    const Ship one = AddShip(0, race, Moved(-2, 0, 0)),
               other = AddShip(5, race, Moved(-1, 0, 0));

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
    Frame(3);
    assert(At(one.glow + 48, -2) && At(one.glow + 52, 0) && At(other.glow + 48, -1) && At(one.still + 48, 0));

    // In a bend the ship turns around itself and the camera with it, however long the picture takes. The
    // ship is at x 100 and goes by -1 while it turns, slowly or as in a barrel roll.
    const std::uintptr_t camera = Take(0x3d0);
    Put(Image(0xa8a6e8), camera);
    for (const float angle : {0.02f, 0.13f}) {
        const Matrix bend = Turned(angle, 99 - 100 * std::cos(angle), 0, 100 * std::sin(angle));
        const Ship turning = AddShip(2, race, bend);
        Put(camera + 0x3c8, turning.object);
        Put(Image(0x121abf0), std::array{bend[12], bend[13], bend[14], 1.0f});
        Frame(0);
        for (const float t : {0.5f, 1.0f, 4.0f, 8.0f}) {
            Frame(t);
            const auto middle = Drawn(turning.hull, {100, 0, 0}), nose = Drawn(turning.hull, {105, 0, 0});
            assert(std::abs(middle[0] - (100 - t)) < 1e-3f && std::abs(middle[2]) < 1e-3f);
            assert(std::abs(nose[0] - middle[0] - 5 * std::cos(t * angle)) < 5e-3f);
            assert(std::abs(nose[2] - middle[2] + 5 * std::sin(t * angle)) < 5e-3f);
            // What the camera does to those places.
            const auto way = PhotoMemory::Read<std::array<float, 4>>(Image(0x121abf0));
            const auto turn = PhotoMemory::Read<std::array<float, 4>>(Image(0x121ac00));
            const float half = std::acos(turn[3]);
            const bool slow = turn[3] >= 0.999f;
            const float part = slow ? t : std::sin(t * half) / std::sin(half);
            const float rest = slow ? 1 - t : std::sin((1 - t) * half) / std::sin(half);
            const float y = turn[1] * part, w = turn[3] * part + rest;
            for (const auto& [x, drawn] : {std::pair{100.0f, middle}, std::pair{105.0f, nose}}) {
                assert(std::abs(x * (1 - 2 * y * y) + way[0] * t - drawn[0]) < 1e-3f);
                assert(std::abs(x * -2 * y * w + way[2] * t - drawn[2]) < 1e-3f);
            }
        }
        Frame(0);
        assert(PhotoMemory::Read<Matrix>(turning.hull) == bend);
    }
    // One that stands, as that of CAMERA TRACK.
    Put(Image(0x121abf0), std::array{0.0f, 0.0f, 0.0f, 1.0f});
    Frame(2);
    assert(At(Image(0x121abf0), 0));
    // A table that is not where it should be.
    Put(Image(0x626606), std::uint32_t(Size));
    Frame(1);
    assert(At(one, 0));
    std::puts("photo flames: ok");
}
