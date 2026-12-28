// SPDX-License-Identifier: GPL-2.0-or-later
// The lamps of photo mode as the GOW3_PHOTO_LIGHT file gives them.
#include <cassert>
#include <cstdio>

#include "video_core/renderer_vulkan/vk_photo_lamps.h"

int main() {
    using namespace Vulkan::Photo;
    assert(!ParseLighting("").Changes());
    assert(!ParseLighting("0 0 0 0 0 0 0 0\n").Changes()); // no range
    assert(!ParseLighting("nan 1 2\nhello\n").Changes());
    assert(!ParseLighting("0 0 0 1 1 1 nan\n").Changes());

    const auto one = ParseLighting("1 2 3 40 50 60 7");
    assert(one.Changes() && one.count == 1 && one.scene == 1.0f);
    assert((one.lamps[0].position == std::array{1.0f, 2.0f, 3.0f}));
    assert((one.lamps[0].color == std::array{40.0f, 50.0f, 60.0f}));
    assert(one.lamps[0].range == 7.0f && one.lamps[0].size == Lamp{}.size);
    assert(one.lamps[0].shadows && one.lamps[0].lights == Lamp::Everything);

    const auto all = ParseLighting("scene 0.1 0.7 3\n"
                                   "1 0 0 1 1 1 5 0.2 0.4 1 0\n\n"
                                   "2 0 0 1 1 1 5 0.2 0.4 2\n"
                                   "9 0 0 1 1 1 5 0.2 0.4 3\n" // lights nothing known
                                   "3 0 0 1 1 1 5\n4 0 0 1 1 1 5\n5 0 0 1 1 1 5\n6 0 0 1 1 1 5\n");
    assert(all.scene == 0.1f && all.paint == 0.7f && all.show == Lighting::Surfaces);
    assert(all.count == MaxLamps && all.lamps[4].position[0] == 5.0f);
    assert(all.lamps[0].lights == Lamp::Ships && !all.lamps[0].shadows);
    assert(all.lamps[1].lights == Lamp::Track && all.lamps[1].shadows);

    const auto placed = ParseLighting("1 0 0 1 1 1 5\nhere 2\n2 0 0 1 1 1 5\nhere 9\n3 0 0 1 1 1 5");
    assert(placed.count == 3 && placed.lamps[0].place == 0 && placed.lamps[1].place == 2 &&
           placed.lamps[2].place == 0);

    assert(ParseLighting("scene 0").Changes() && ParseLighting("scene 0").count == 0);
    assert(ParseLighting("scene -1").scene == 1.0f);
    assert(one.CastsShadows() && !ParseLighting("1 2 3 4 5 6 7 0.3 0.5 0 0").CastsShadows());
    assert(ParseLighting("1 2 3 4 5 6 7") == ParseLighting("1 2 3 4 5 6 7 0.3"));
    std::puts("photo lamps: ok");
}
