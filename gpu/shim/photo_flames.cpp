// SPDX-License-Identifier: GPL-2.0-or-later
#include "photo_flames.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <utility>
#include <vector>

#include "photo_game.h"
#include "photo_memory.h"

namespace PhotoFlames {
namespace {

using PhotoMemory::Image;
using PhotoMemory::Read;
using PhotoMemory::Row;
using Matrix = std::array<std::array<float, 4>, 4>;
using Place = std::array<float, 3>;
using Turn = std::array<float, 4>;

/// The camera's movement in a frame of the race, set when the game starts a picture: a place and a
/// quaternion.
constexpr std::uintptr_t CameraPlace = 0x121abf0, CameraTurn = 0x121ac00;

struct Ship {
    Matrix movement; ///< in a frame of the race
    Turn turn;       ///< of that
    Place place;
    bool has_camera; ///< the camera goes with it
    std::vector<std::uintptr_t> movements; ///< of its parts, in the table of what is drawn
    std::vector<std::uintptr_t> flares, trails; ///< of its engine: these are in the world by themselves
};
std::vector<Ship> ships; ///< of the picture that is being blended
float last_moment = 0.0f;

/// As it was before Follow.
template <typename T>
struct Kept {
    std::uintptr_t at;
    T value;
};
std::vector<Kept<Matrix>> matrices;
std::vector<Kept<Place>> points;

template <typename T>
void Write(std::uintptr_t at, const T& value) {
    std::memcpy(reinterpret_cast<void*>(at), &value, sizeof(T));
}

template <typename T>
T Move(const T& from, float w, const Matrix& way) {
    T to = from;
    for (std::size_t j = 0; j < to.size(); ++j) {
        to[j] = from[0] * way[0][j] + from[1] * way[1][j] + from[2] * way[2][j] + w * way[3][j];
    }
    return to;
}

/// The parts right below the ship. The first is its hull, and all get the movement of that: the glow in
/// the engine has one of its own, which would take it out of the ship.
void FindParts(std::uintptr_t object_of_ship, Ship& ship) {
    const auto [rows, end] = PhotoMemory::Rows();
    for (std::uintptr_t row = rows; row < end; row += Row::Size) {
        const auto object = Read<std::uintptr_t>(row + Row::Object);
        if (!Read<std::uint8_t>(row + Row::Used) || !Read<std::uint8_t>(row + Row::Drawn) || !object ||
            Read<std::uintptr_t>(object + 0x10) != object_of_ship) {
            continue;
        }
        const auto movement = Read<Matrix>(row + Row::Movement);
        const bool moves = movement[3][0] != 0.0f || movement[3][1] != 0.0f || movement[3][2] != 0.0f;
        if (ship.movements.empty()) {
            ship.movement = movement;
        } else if (!moves) { // some have none, and need none
            continue;
        }
        ship.movements.push_back(row + Row::Movement);
    }
}

/// The quaternion of a movement's turn.
Turn TurnOf(const Matrix& m) {
    const float w = std::sqrt(std::max(1e-6f, 1.0f + m[0][0] + m[1][1] + m[2][2])) / 2;
    return {(m[1][2] - m[2][1]) / (4 * w), (m[2][0] - m[0][2]) / (4 * w), (m[0][1] - m[1][0]) / (4 * w), w};
}

/// The ship's movement at a moment of the picture: it goes straight on, and turns around itself just as
/// the game turns the camera (0x3ae029), which is a little off where that takes a short cut.
Matrix WayOf(const Ship& ship, float moment) {
    float turned_part = moment, still_part = 1.0f - moment;
    if (ship.turn[3] < 0.999f) {
        const float half = std::acos(ship.turn[3]);
        turned_part = std::sin(moment * half) / std::sin(half);
        still_part = std::sin((1.0f - moment) * half) / std::sin(half);
    }
    const float x = ship.turn[0] * turned_part, y = ship.turn[1] * turned_part;
    const float z = ship.turn[2] * turned_part, w = ship.turn[3] * turned_part + still_part;
    Matrix way{{{1 - 2 * (y * y + z * z), 2 * (x * y + z * w), 2 * (x * z - y * w), 0},
                {2 * (x * y - z * w), 1 - 2 * (x * x + z * z), 2 * (y * z + x * w), 0},
                {2 * (x * z + y * w), 2 * (y * z - x * w), 1 - 2 * (x * x + y * y), 0},
                {0, 0, 0, 1}}};
    const Place once = Move(ship.place, 1.0f, ship.movement), turned = Move(ship.place, 1.0f, way);
    for (int i = 0; i < 3; ++i) {
        way[3][i] = ship.place[i] + (once[i] - ship.place[i]) * moment - turned[i];
    }
    return way;
}

void Find() {
    const auto race = Read<std::uintptr_t>(Image(PhotoMemory::Race));
    if (!race) {
        return;
    }
    const auto camera = Read<std::uintptr_t>(Image(0xa8a6e8));
    const auto shown = camera ? Read<std::uintptr_t>(camera + 0x3c8) : 0;
    const auto way = Read<Place>(Image(CameraPlace));
    const bool goes = std::hypot(way[0], way[1], way[2]) > 0.01f; // that of CAMERA TRACK stands
    for (const std::uintptr_t object_of_ship : Read<std::array<std::uintptr_t, 8>>(race + PhotoMemory::Ships)) {
        Ship ship{};
        if (object_of_ship) {
            FindParts(object_of_ship, ship);
        }
        const auto matrix = object_of_ship ? Read<std::uintptr_t>(object_of_ship + 0x68) : 0;
        if (ship.movements.empty() || !matrix) {
            continue;
        }
        ship.turn = TurnOf(ship.movement);
        ship.place = Read<Place>(matrix + 48);
        ship.has_camera = goes && object_of_ship == shown;
        // Each object's class is at +0, the next one beside it at +0x18, the first one below it at +0x20.
        std::vector<std::uintptr_t> next{Read<std::uintptr_t>(object_of_ship + 0x20)};
        while (!next.empty()) {
            const std::uintptr_t object = next.back();
            next.pop_back();
            if (!object) {
                continue;
            }
            const auto kind = Read<std::uintptr_t>(object);
            if (kind == Image(0x9944b0)) { // EngineFlare: the flare and the light
                ship.flares.push_back(Read<std::uintptr_t>(object + 0x68));
            } else if (kind == Image(0x9956d0)) { // Trail: the flame
                ship.trails.push_back(Read<std::uintptr_t>(object + 0x80));
            }
            next.push_back(Read<std::uintptr_t>(object + 0x18));
            next.push_back(Read<std::uintptr_t>(object + 0x20));
        }
        ships.push_back(std::move(ship));
    }
}

} // namespace

void PutBack() {
    for (const auto& [at, value] : matrices) {
        Write(at, value);
    }
    for (const auto& [at, value] : points) {
        Write(at, value);
    }
    matrices.clear();
    points.clear();
}

void Follow() {
    const float moment = runtime_wipeout_photo_moment();
    if (moment <= last_moment || last_moment == 0.0f) { // another picture, or none
        ships.clear();
        if (moment > 0.0f) {
            Find();
        }
    }
    last_moment = moment;
    if (moment <= 0.0f) {
        return;
    }
    for (const Ship& ship : ships) {
        const Matrix way = WayOf(ship, moment);
        // The game takes this times the moment, and the rest of it from where the ship is (0x627c0b).
        // From the ship's own movement that is a straight line, which over 100 % leaves the camera's.
        Matrix part = way;
        for (int i = 0; i < 4; ++i) {
            for (int j = 0; j < 4; ++j) {
                const float still = i == j ? 1.0f : 0.0f;
                part[i][j] = still + (way[i][j] - still) / moment;
            }
        }
        for (const std::uintptr_t at : ship.movements) {
            matrices.emplace_back(at, Read<Matrix>(at));
            Write(at, part);
        }
        if (ship.has_camera) { // the game turns it itself, but around the world's middle
            Write(Image(CameraPlace), Place{part[3][0], part[3][1], part[3][2]});
            Write(Image(CameraTurn), ship.turn);
        }
        for (const std::uintptr_t at : ship.flares) {
            if (!at) {
                continue;
            }
            Matrix place = matrices.emplace_back(at, Read<Matrix>(at)).value;
            for (auto& line : place) {
                line = Move(line, line[3], way);
            }
            Write(at, place);
        }
        for (const std::uintptr_t trail : ship.trails) {
            constexpr std::uintptr_t First = 0x30, Point = 0x50, Points = 55;
            for (std::uintptr_t at = trail + First; trail && at < trail + First + Points * Point; at += Point) {
                Write(at, Move(points.emplace_back(at, Read<Place>(at)).value, 1.0f, way));
            }
        }
    }
}

} // namespace PhotoFlames
