// SPDX-License-Identifier: GPL-2.0-or-later
// wipeout: the way a lamp of photo mode is moved while its photo is taken: a curve through points,
// each with two handles, as drawn with a pen tool. No Vulkan here, so tests/test_photo_page.cpp runs
// without a device.
#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <optional>
#include <vector>

#include "video_core/renderer_vulkan/vk_photo_camera.h"

namespace Vulkan::Photo {

[[nodiscard]] inline Vec3 Plus(const Vec3& a, const Vec3& b, float times = 1.0f) noexcept {
    return {a[0] + b[0] * times, a[1] + b[1] * times, a[2] + b[2] * times};
}
[[nodiscard]] inline Vec3 Mix(const Vec3& a, const Vec3& b, float part) noexcept {
    return Plus(a, Plus(b, a, -1.0f), part);
}
[[nodiscard]] inline float Length(const Vec3& v) noexcept {
    return std::sqrt(Dot(v, v));
}
[[nodiscard]] inline Vec3 Unit(const Vec3& v) noexcept {
    return Plus({}, v, 1.0f / std::max(Length(v), 1e-6f));
}

inline constexpr int PathSteps = 42; ///< as many as the photo has frames

struct Path {
    static constexpr int MaxPoints = 16, All = -1;
    enum Side : int { In, Out };

    struct Point {
        Vec3 position{};
        std::optional<Vec3> aim{}; ///< where the lamp points there; none: at the target
        /// From the point to its handles. None: as a smooth curve has it; of no length: removed.
        std::array<std::optional<Vec3>, 2> handles{};
        bool split = false; ///< the handles are not held in one line
        bool operator==(const Point&) const = default;
    };
    /// The lamp at a step of its way.
    struct Step {
        Vec3 position{}, direction{};
    };

    std::vector<Point> points;
    Vec3 target{}; ///< the ship
    int chosen = All;
    std::optional<Side> handle; ///< of the chosen point

    [[nodiscard]] int Count() const noexcept {
        return int(points.size());
    }
    [[nodiscard]] Vec3 Handle(int i, Side side) const noexcept {
        const Point& point = points[i];
        if (point.handles[side]) {
            return *point.handles[side];
        }
        const Vec3& last = points[std::max(i - 1, 0)].position;
        const Vec3& next = points[std::min(i + 1, Count() - 1)].position;
        const float length = Length(Plus(side == In ? last : next, point.position, -1.0f));
        return Plus({}, Unit(Plus(next, last, -1.0f)), (side == In ? -length : length) / 3.0f);
    }
    [[nodiscard]] bool HasHandle(int i, Side side) const noexcept {
        return (side == In ? i > 0 : i + 1 < Count()) && Length(Handle(i, side)) > 1e-4f;
    }
    /// Whether the chosen point has all handles it can have.
    [[nodiscard]] bool HasAllHandles() const noexcept {
        return (chosen == 0 || HasHandle(chosen, In)) && (chosen + 1 == Count() || HasHandle(chosen, Out));
    }
    /// The place of what is chosen; of all points, that of the middle one.
    [[nodiscard]] Vec3 Place() const noexcept {
        const Vec3 at = points[Standing()].position;
        return handle ? Plus(at, Handle(chosen, *handle)) : at;
    }
    /// The lamp, while it is not on its way.
    [[nodiscard]] Step Stand() const noexcept {
        return {points[Standing()].position, Direction(Standing())};
    }

    /// To the next point: all of them come before the first.
    void Choose(int way) noexcept {
        chosen = (chosen + 1 + way + Count() + 1) % (Count() + 1) - 1;
        handle.reset();
    }
    /// From one handle over the point to the other.
    void ChooseHandle(Side side) noexcept {
        if (handle) {
            handle = *handle == side ? handle : std::nullopt;
        } else if (chosen >= 0 && HasHandle(chosen, side)) {
            handle = side;
        }
    }
    void MoveTo(const Vec3& place) {
        const Vec3 way = Plus(place, Place(), -1.0f);
        if (chosen == All) {
            for (Point& point : points) {
                point.position = Plus(point.position, way);
            }
        } else if (!handle) {
            points[chosen].position = Plus(points[chosen].position, way);
        } else {
            Point& point = points[chosen];
            const Side other = *handle == In ? Out : In;
            const Vec3 moved = Plus(Handle(chosen, *handle), way);
            if (!point.split) {
                point.handles[other] = Plus({}, Unit(moved), -Length(Handle(chosen, other)));
            }
            point.handles[*handle] = moved;
        }
    }
    void Aim(const Vec3& direction) {
        for (int i = 0; i < Count(); ++i) {
            if (chosen == All || chosen == i) {
                points[i].aim = direction;
            }
        }
    }
    /// After the chosen point: on the curve, or on from its end. `aside`: from a single point.
    void Add(const Vec3& aside) {
        if (Count() >= MaxPoints) {
            return;
        }
        const int at = chosen == All ? Count() - 1 : chosen;
        const Vec3& from = points[at].position;
        const Vec3 place = at + 1 < Count() ? Curve(at, 0.5f)
                           : at > 0         ? Plus(from, Unit(Plus(from, points[at - 1].position, -1.0f)), Length(aside))
                                            : Plus(from, aside);
        points.insert(points.begin() + at + 1, Point{.position = place});
        chosen = at + 1;
        handle.reset();
    }
    /// The chosen handle or point. The last point stays.
    void Remove() {
        if (handle) {
            points[chosen].handles = {Handle(chosen, In), Handle(chosen, Out)};
            points[chosen].handles[*handle] = Vec3{};
            points[chosen].split = true;
            handle.reset();
        } else if (chosen >= 0 && Count() > 1) {
            points.erase(points.begin() + chosen);
            chosen = std::max(chosen - 1, 0);
        }
    }
    /// Gives the chosen point the handles it does not have; with all there, splits or joins them.
    void Bend() {
        if (chosen == All) {
            return;
        }
        Point& point = points[chosen];
        if (HasAllHandles()) {
            point.handles = {Handle(chosen, In), Handle(chosen, Out)};
            point.split = !point.split;
        } else {
            point.handles = {};
            point.split = false;
        }
    }

    /// The whole way in even steps.
    [[nodiscard]] std::array<Step, PathSteps> Steps() const {
        constexpr int Parts = 24; // of the curve between two points
        std::vector<Step> fine{{points[0].position, Direction(0)}};
        std::vector<float> lengths{0.0f};
        for (int i = 0; i + 1 < Count(); ++i) {
            const bool aimed = points[i].aim || points[i + 1].aim;
            for (int part = 1; part <= Parts; ++part) {
                const float along = float(part) / Parts;
                const Vec3 at = Curve(i, along);
                lengths.push_back(lengths.back() + Length(Plus(at, fine.back().position, -1.0f)));
                fine.push_back({at, aimed ? Mix(Direction(i), Direction(i + 1), along) : ToTarget(at)});
            }
        }
        std::array<Step, PathSteps> steps;
        std::size_t next = 0;
        for (int i = 0; i < PathSteps; ++i) {
            const float at = lengths.back() * (float(i) + 0.5f) / PathSteps;
            while (next + 1 < fine.size() && lengths[next] < at) {
                ++next;
            }
            const std::size_t last = next > 0 ? next - 1 : 0;
            const float part = lengths[next] > lengths[last] ? (at - lengths[last]) / (lengths[next] - lengths[last]) : 0;
            steps[i] = {Mix(fine[last].position, fine[next].position, part),
                        Unit(Mix(fine[last].direction, fine[next].direction, part))};
        }
        return steps;
    }

private:
    [[nodiscard]] int Standing() const noexcept {
        return chosen == All ? Count() / 2 : chosen;
    }
    [[nodiscard]] Vec3 ToTarget(const Vec3& from) const noexcept {
        const Vec3 way = Plus(target, from, -1.0f);
        return Length(way) > 1e-3f ? Unit(way) : Vec3{0, 0, 1};
    }
    [[nodiscard]] Vec3 Direction(int i) const noexcept {
        return points[i].aim ? *points[i].aim : ToTarget(points[i].position);
    }
    /// From point `i` to the next one.
    [[nodiscard]] Vec3 Curve(int i, float part) const noexcept {
        const Vec3 &a = points[i].position, &d = points[i + 1].position;
        const Vec3 b = Plus(a, Handle(i, Out)), c = Plus(d, Handle(i + 1, In));
        const Vec3 ab = Mix(a, b, part), bc = Mix(b, c, part), cd = Mix(c, d, part);
        return Mix(Mix(ab, bc, part), Mix(bc, cd, part), part);
    }
};

} // namespace Vulkan::Photo
