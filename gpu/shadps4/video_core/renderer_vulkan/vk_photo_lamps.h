// SPDX-License-Identifier: GPL-2.0-or-later
// wipeout: the lamps of photo mode. No Vulkan here, so tests/test_photo_page.cpp runs without a
// device.
#pragma once

#include <algorithm>
#include <array>
#include <cmath>

namespace Vulkan::Photo {

inline constexpr int MaxLamps = 5;

struct Lamp {
    enum Lights : int { Everything = 0, Ships = 1, Track = 2 };

    std::array<float, 3> position{}; ///< in the world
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

    /// The faces of a cube around it that the light falls on, a bit each: +x -x +y -y +z -z.
    [[nodiscard]] unsigned Faces() const noexcept {
        // A face reaches 54.7 degrees from its axis, at its corners. A little more, as the map is
        // read next to the surface.
        const float widest = std::acos(std::max(outer, -1.0f)) + 0.9553f + 0.05f;
        unsigned faces = 0;
        for (int i = 0; i < 6; ++i) {
            const float along = i % 2 ? -direction[i / 2] : direction[i / 2];
            faces |= unsigned(widest >= 3.1416f || along > std::cos(widest)) << i;
        }
        return faces;
    }
};

struct Lighting {
    std::array<Lamp, MaxLamps> lamps{};
    int count = 0;
    float scene = 1.0f; ///< level of the game's own light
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

} // namespace Vulkan::Photo
