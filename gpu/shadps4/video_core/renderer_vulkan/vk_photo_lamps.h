// SPDX-License-Identifier: GPL-2.0-or-later
// wipeout: the lamps of photo mode. No Vulkan here, so tests/test_photo_lamps.cpp runs without a
// device.
//
// GOW3_PHOTO_LIGHT=<file> sets them until the game's page has them. A line for each lamp:
//   x y z red green blue range [size [shine [lights [shadows]]]]
// and if wanted
//   scene <level> [paint [show]]   for the picture
//   here <1-4>                     the lamps below stand where the camera has them that is on the
//                                  screen when the number first appears
#pragma once

#include <algorithm>
#include <array>
#include <cstdio>
#include <string>

namespace Vulkan::Photo {

inline constexpr int MaxLamps = 5;

struct Lamp {
    enum Lights : int { Everything = 0, Ships = 1, Track = 2 };

    static constexpr int World = -1;

    std::array<float, 3> position{}; ///< right, up and forward of the camera of `place`
    int place = 0; ///< 0: the camera photo mode opened with, World: `position` is in the world
    std::array<float, 3> color{};
    float range = 12.0f;
    float size = 0.3f;  ///< its radius: soft shadows
    float shine = 0.5f; ///< of the surfaces that shine in the game, 1: polished paint
    int lights = Everything;
    bool shadows = true;
    /// A beam: where it points in the world, and the cosines at which it starts to fade and ends.
    /// As they are here it shines everywhere.
    std::array<float, 3> direction{0.0f, 0.0f, 1.0f};
    float inner = -2.0f, outer = -3.0f;
    bool operator==(const Lamp&) const = default;
};

struct Lighting {
    enum Show : int { Picture = 0, Normals = 1, Reached = 2, Surfaces = 3 };

    std::array<Lamp, MaxLamps> lamps{};
    int count = 0;
    float scene = 1.0f; ///< level of the game's own light
    float paint = 0.5f; ///< the least shine of a ship, most of them matt in the game
    int show = Picture;
    bool operator==(const Lighting&) const = default;

    [[nodiscard]] bool CastsShadows() const noexcept {
        return std::any_of(lamps.begin(), lamps.begin() + count,
                           [](const Lamp& lamp) { return lamp.shadows; });
    }
    /// Whether the picture differs from the game's own.
    [[nodiscard]] bool Changes() const noexcept {
        return count > 0 || scene != 1.0f;
    }
};

/// Lines that make no sense are left out, and lamps past the last.
[[nodiscard]] inline Lighting ParseLighting(const std::string& text) {
    Lighting out;
    int place = 0;
    for (std::size_t start = 0; start < text.size();) {
        const std::size_t end = std::min(text.find('\n', start), text.size());
        const std::string line = text.substr(start, end - start);
        start = end + 1;
        float level = 1.0f, paint = 0.5f;
        int show = 0;
        if (std::sscanf(line.c_str(), " scene %f %f %d", &level, &paint, &show) >= 1) {
            if (level >= 0.0f && paint >= 0.0f) {
                out.scene = level;
                out.paint = paint;
                out.show = show;
            }
            continue;
        }
        if (int n = 0; std::sscanf(line.c_str(), " here %d", &n) == 1) {
            place = n > 0 && n < MaxLamps ? n : 0;
            continue;
        }
        Lamp lamp;
        lamp.place = place;
        int shadows = 1;
        const int fields = std::sscanf(
            line.c_str(), "%f %f %f %f %f %f %f %f %f %d %d", &lamp.position[0], &lamp.position[1],
            &lamp.position[2], &lamp.color[0], &lamp.color[1], &lamp.color[2], &lamp.range,
            &lamp.size, &lamp.shine, &lamp.lights, &shadows);
        lamp.shadows = shadows != 0;
        // Written so that a NaN fails as well.
        if (fields >= 7 && lamp.range > 0.0f && lamp.size >= 0.0f && lamp.shine >= 0.0f &&
            lamp.lights >= Lamp::Everything && lamp.lights <= Lamp::Track &&
            out.count < MaxLamps) {
            out.lamps[out.count++] = lamp;
        }
    }
    return out;
}

} // namespace Vulkan::Photo
