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
    std::free(memory);
    std::puts("photo history: ok");
}
