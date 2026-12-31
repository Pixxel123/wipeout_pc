// SPDX-License-Identifier: GPL-2.0-or-later
// Memory goes back step by step, and to the present again.
#undef NDEBUG
#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <vector>

#include "photo_history.h"

using namespace PhotoRewind;

int main() {
    constexpr int Count = 4096; // values, four pages
    auto* memory = static_cast<std::uint32_t*>(std::aligned_alloc(4096, Count * 4));
    const auto at = [&](int i) { return reinterpret_cast<std::uintptr_t>(&memory[i]); };
    for (int i = 0; i < Count; ++i) {
        memory[i] = i;
    }
    Watch watch;
    watch.Add(at(100), 200 * 4);
    watch.Add(at(1000), 100 * 4); // over the end of a page
    const auto watched = [](int i) { return (i >= 100 && i < 300) || (i >= 1000 && i < 1100); };
    History history{8};
    history.Set(watch);
    std::srand(1);
    std::vector<std::vector<std::uint32_t>> past;
    const auto now = [&] { return std::vector<std::uint32_t>(memory, memory + Count); };
    for (int step = 0; step < 20; ++step) {
        history.Record();
        past.push_back(now());
        for (int n = 0; n < 300; ++n) {
            memory[std::rand() % Count] = std::rand();
        }
    }
    history.Record();
    const auto present = now();
    assert(history.Steps() == 8);
    for (const int back : {1, 8, 3, 0, 5, 2, 0}) {
        history.Show(back);
        assert(history.Shown() == back);
        const auto& then = back ? past[past.size() - back] : present;
        for (int i = 0; i < Count; ++i) {
            assert(memory[i] == (watched(i) ? then[i] : present[i]));
        }
    }
    // The paused game changes a value itself: it stays. One it works out from the past does not.
    int own = 100, derived = -1;
    while (past[past.size() - 4][own] == present[own]) {
        ++own;
    }
    for (int i = own + 1; i < 300 && derived < 0; ++i) {
        derived = past[past.size() - 4][i] != present[i] ? i : -1;
    }
    memory[own] = 7;
    history.Show(4);
    assert(memory[own] == 7 && memory[derived] == past[past.size() - 4][derived]);
    memory[derived] = 9;
    history.Show(0);
    assert(memory[own] == 7 && memory[derived] == present[derived]);
    // A place that is no longer watched is left alone, a new one has no past yet.
    memory[own] = present[own];
    Watch other;
    other.Add(at(100), 100 * 4);
    other.Add(at(2000), 10 * 4);
    history.Set(other);
    history.Show(6);
    for (int i = 0; i < Count; ++i) {
        assert(memory[i] == (i >= 100 && i < 200 ? past[past.size() - 6][i] : present[i]));
    }
    history.Show(0);
    assert(now() == present);
    // Links between objects stay, also new ones, and so does what has been removed.
    history.Clear();
    Watch links;
    links.Add(at(100), 8 * 4);
    links.Add(at(200), 2 * 4, true);
    history.Set(links);
    const auto put = [&](int i, std::uint64_t value) { std::memcpy(&memory[i], &value, 8); };
    put(100, 0x1001234560), put(102, 0), put(104, 0x3f800000'3f000000), put(106, 5), put(200, 0x1001234560);
    history.Record();
    put(100, 0), put(102, 0x1007654320), put(104, 0x3f000000'3f800000), put(106, 6), put(200, 0);
    history.Record();
    history.Drop(at(106), 8);
    history.Show(1);
    const auto get = [&](int i) { std::uint64_t value; std::memcpy(&value, &memory[i], 8); return value; };
    assert(get(100) == 0 && get(102) == 0x1007654320 && get(104) == 0x3f800000'3f000000 && get(106) == 6);
    assert(get(200) == 0x1001234560);
    history.Show(0);
    assert(get(104) == 0x3f000000'3f800000 && get(200) == 0);
    // Memory in use again has no past, up to the end of the new thing.
    history.ForgetPast(at(104), 4);
    history.Show(1);
    assert(get(104) == 0x3f800000'3f800000);
    history.Show(0);
    assert(get(104) == 0x3f000000'3f800000);
    // An address that the paused game puts in the place of a number stays, at every step after.
    put(104, 0x1001234560);
    history.Show(1);
    assert(get(104) == 0x1001234560);
    history.Show(0);
    assert(get(104) == 0x1001234560);
    history.Clear();
    history.Set(links);
    put(104, 0x3f800000'3f000000);
    history.Record();
    put(104, 0);
    history.Record();
    history.Show(1);
    assert(get(104) == 0x3f800000'3f000000);
    put(104, 0x1001234560); // over what was put back
    history.Show(0);
    assert(get(104) == 0x1001234560);
    // Pages that were still take turns; what changes there is found a little later, and goes back.
    history.Clear();
    Watch still;
    still.Add(at(0), Count * 4);
    history.Set(still);
    for (int i = 0; i < 40; ++i) {
        history.Record(false);
    }
    const auto before = now();
    memory[5] = 1, memory[1500] = 2;
    const auto after = now();
    history.Record(false), history.Record(false), history.Record(false);
    history.Show(3);
    assert(now() == before);
    history.Show(0);
    assert(now() == after);
    memory[5] = 3, memory[1500] = 4;
    const auto last = now();
    history.Record(true);
    history.Show(1);
    assert(now() == after);
    history.Show(0);
    assert(now() == last);
    // Not those with links, which are always of one moment.
    history.Clear();
    Watch pool;
    pool.Add(at(0), Count * 4, true);
    history.Set(pool);
    for (int i = 0; i < 40; ++i) {
        history.Record(false);
    }
    const auto whole = now();
    memory[5] = 6, memory[1500] = 7;
    const auto changed = now();
    history.Record(false);
    memory[5] = 8, memory[700] = 9; // the paused game's do not stay either
    history.Show(1);
    assert(now() == whole);
    history.Show(0);
    assert(now() == changed);
    std::free(memory);
    std::puts("photo history: ok");
}
