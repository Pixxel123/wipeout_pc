// SPDX-License-Identifier: GPL-2.0-or-later
// wipeout: reads the running game's memory, for photo mode's rewinding and flames.
#pragma once

#include <cstdint>
#include <cstring>
#include <utility>

// src/probe.c, src/runtime_memory.c
extern "C" unsigned char* runtime_image_base(void);
extern "C" uint64_t runtime_image_size(void);
extern "C" int runtime_memory_mapping(uintptr_t address, uintptr_t* start, uintptr_t* end);

namespace PhotoMemory {

template <typename T>
T Read(std::uintptr_t at) {
    T value;
    std::memcpy(&value, reinterpret_cast<const void*>(at), sizeof(T));
    return value;
}

inline std::uintptr_t Image(std::uintptr_t offset) {
    return reinterpret_cast<std::uintptr_t>(runtime_image_base()) + offset;
}

/// The race, whose eight ships are at +0x17888.
constexpr std::uintptr_t Race = 0xa78e98, Ships = 0x17888;

/// A row of the table of what is drawn: its object, and the matrix of its last movement.
struct Row {
    static constexpr std::uintptr_t Size = 0x360, Used = 0x114, Object = 0x2a0, Drawn = 0x306, Movement = 0x320;
};
/// That table's start and end, 0 when not known. A patch can move and enlarge it, so its code is read.
inline std::pair<std::uintptr_t, std::uintptr_t> Rows() {
    if (Read<std::uint32_t>(Image(0x627ba2)) >> 8 != 0x358d4c || // lea table(%rip), %r14
        Read<std::uint16_t>(Image(0x626604)) != 0x3d48) {        // cmp $rows, %rax
        return {};
    }
    const std::uintptr_t table = Image(0x627baa) + std::intptr_t(Read<std::int32_t>(Image(0x627ba6)));
    const std::uintptr_t size = Read<std::uint32_t>(Image(0x626606)) * Row::Size;
    if (table < Image(0) || table + size > Image(runtime_image_size())) { // not in the game's heap
        return {};
    }
    return {table, table + size};
}

} // namespace PhotoMemory
