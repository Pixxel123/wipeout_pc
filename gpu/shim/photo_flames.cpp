// SPDX-License-Identifier: GPL-2.0-or-later
#include "photo_flames.h"

#include <array>
#include <cstdint>
#include <cstring>
#include <optional>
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

/// What belongs to a ship's engine and is in the world by itself.
struct Engine {
    Matrix movement; ///< of the ship in a frame of the race
    std::vector<std::uintptr_t> flares, trails;
};
std::vector<Engine> engines; ///< of the picture that is being blended
float last_moment = 0.0f;

/// As it was before Follow.
template <typename T>
struct Kept {
    std::uintptr_t at;
    T value;
};
std::vector<Kept<Matrix>> flares;
std::vector<Kept<Place>> points;

template <typename T>
void Write(std::uintptr_t at, const T& value) {
    std::memcpy(reinterpret_cast<void*>(at), &value, sizeof(T));
}

/// The movement of the ship's hull, the first of the parts right below it. The other parts get it, too:
/// the glow in the engine has one of its own, which would take it out of the ship.
std::optional<Matrix> MovementOf(std::uintptr_t ship) {
    std::optional<Matrix> hull;
    const auto [rows, end] = PhotoMemory::Rows();
    for (std::uintptr_t row = rows; row < end; row += Row::Size) {
        const auto object = Read<std::uintptr_t>(row + Row::Object);
        if (!Read<std::uint8_t>(row + Row::Used) || !Read<std::uint8_t>(row + Row::Drawn) || !object ||
            Read<std::uintptr_t>(object + 0x10) != ship) {
            continue;
        }
        const auto movement = Read<Matrix>(row + Row::Movement);
        const bool moves = movement[3][0] != 0.0f || movement[3][1] != 0.0f || movement[3][2] != 0.0f;
        if (!hull) {
            hull = movement;
        } else if (moves) { // some have none, and need none
            Write(row + Row::Movement, *hull);
        }
    }
    return hull;
}

void Find() {
    const auto race = Read<std::uintptr_t>(Image(PhotoMemory::Race));
    if (!race) {
        return;
    }
    for (const std::uintptr_t ship : Read<std::array<std::uintptr_t, 8>>(race + PhotoMemory::Ships)) {
        const auto movement = ship ? MovementOf(ship) : std::nullopt;
        if (!movement) {
            continue;
        }
        Engine& engine = engines.emplace_back();
        engine.movement = *movement;
        // Each object's class is at +0, the next one beside it at +0x18, the first one below it at +0x20.
        std::vector<std::uintptr_t> next{Read<std::uintptr_t>(ship + 0x20)};
        while (!next.empty()) {
            const std::uintptr_t object = next.back();
            next.pop_back();
            if (!object) {
                continue;
            }
            const auto kind = Read<std::uintptr_t>(object);
            if (kind == Image(0x9944b0)) { // EngineFlare: the flare and the light
                engine.flares.push_back(Read<std::uintptr_t>(object + 0x68));
            } else if (kind == Image(0x9956d0)) { // Trail: the flame
                engine.trails.push_back(Read<std::uintptr_t>(object + 0x80));
            }
            next.push_back(Read<std::uintptr_t>(object + 0x18));
            next.push_back(Read<std::uintptr_t>(object + 0x20));
        }
    }
}

} // namespace

void PutBack() {
    for (const auto& [at, value] : flares) {
        Write(at, value);
    }
    for (const auto& [at, value] : points) {
        Write(at, value);
    }
    flares.clear();
    points.clear();
}

void Follow() {
    const float moment = runtime_wipeout_photo_moment();
    if (moment <= last_moment || last_moment == 0.0f) { // another picture, or none
        engines.clear();
        if (moment > 0.0f) {
            Find();
        }
    }
    last_moment = moment;
    for (const Engine& engine : engines) {
        // As the game does it for the ships at 0x627c0b.
        Matrix way = engine.movement;
        for (int i = 0; i < 4; ++i) {
            for (int j = 0; j < 4; ++j) {
                way[i][j] = way[i][j] * moment + (i == j ? 1.0f - moment : 0.0f);
            }
        }
        const auto move = [&way](const auto& from, float w) {
            auto to = from;
            for (std::size_t j = 0; j < to.size(); ++j) {
                to[j] = from[0] * way[0][j] + from[1] * way[1][j] + from[2] * way[2][j] + w * way[3][j];
            }
            return to;
        };
        for (const std::uintptr_t at : engine.flares) {
            if (!at) {
                continue;
            }
            Matrix place = flares.emplace_back(at, Read<Matrix>(at)).value;
            for (auto& line : place) {
                line = move(line, line[3]);
            }
            Write(at, place);
        }
        for (const std::uintptr_t trail : engine.trails) {
            constexpr std::uintptr_t First = 0x30, Point = 0x50, Points = 55;
            for (std::uintptr_t at = trail + First; trail && at < trail + First + Points * Point; at += Point) {
                Write(at, move(points.emplace_back(at, Read<Place>(at)).value, 1.0f));
            }
        }
    }
}

} // namespace PhotoFlames
