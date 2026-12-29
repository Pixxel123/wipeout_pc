// SPDX-License-Identifier: GPL-2.0-or-later
// wipeout: the last seconds of chosen parts of memory, as an undo list: each step keeps what the
// changed pieces held before. Works on plain addresses, so tests/test_photo_history.cpp needs no game.
#pragma once

#include <array>
#include <bitset>
#include <cstdint>
#include <cstring>
#include <deque>
#include <memory>
#include <unordered_map>
#include <vector>

namespace PhotoRewind {

/// Which values of memory are watched, as whole pages with a bit for each value.
class Watch {
public:
    static constexpr std::uintptr_t PageBytes = 4096;
    static constexpr int Values = PageBytes / 4;

    void Add(std::uintptr_t at, std::uintptr_t size) {
        for (std::uintptr_t a = at & ~std::uintptr_t(3); a < at + size;) {
            auto& page = pages[a & ~(PageBytes - 1)];
            do {
                page.set((a & (PageBytes - 1)) / 4);
                a += 4;
            } while (a < at + size && (a & (PageBytes - 1)));
        }
    }
    std::unordered_map<std::uintptr_t, std::bitset<Values>> pages;
};

class History {
public:
    explicit History(int steps) : limit{steps} {}

    /// Watches these values from now on. What was watched before and still is keeps its past.
    void Set(const Watch& watch) {
        for (auto& page : pages) {
            const auto found = watch.pages.find(page->at);
            const auto wanted = found != watch.pages.end() ? found->second : std::bitset<Watch::Values>{};
            if (page->values != wanted) {
                Fill(*page, wanted);
            }
        }
        for (const auto& [at, wanted] : watch.pages) {
            if (index.try_emplace(at, std::uint32_t(pages.size())).second) {
                pages.push_back(std::make_unique<Page>());
                pages.back()->at = at;
                Fill(*pages.back(), wanted);
            }
        }
    }
    void Clear() {
        *this = History{limit};
    }
    /// One step: remembers what has changed since the last one.
    void Record() {
        Step step;
        for (std::uint32_t p = 0; p < pages.size(); ++p) {
            Page& page = *pages[p];
            for (int i = 0; i < Pieces; ++i) {
                if (!(page.pieces >> i & 1)) {
                    continue;
                }
                std::uint32_t* const held = &page.present[i * PieceValues];
                const void* const memory = reinterpret_cast<const void*>(page.at + i * PieceValues * 4);
                if (std::memcmp(held, memory, PieceValues * 4) != 0) {
                    auto& piece = step.emplace_back(Piece{p, std::uint32_t(i), {}});
                    std::memcpy(piece.before.data(), held, PieceValues * 4);
                    std::memcpy(held, memory, PieceValues * 4);
                }
            }
        }
        steps.push_back(std::move(step));
        if (int(steps.size()) > limit) {
            steps.pop_front();
        }
    }
    [[nodiscard]] int Steps() const noexcept {
        return int(steps.size());
    }
    [[nodiscard]] int Shown() const noexcept {
        return shown;
    }
    [[nodiscard]] std::size_t Bytes() const noexcept {
        std::size_t bytes = pages.size() * sizeof(Page);
        for (const Step& step : steps) {
            bytes += step.capacity() * sizeof(Piece);
        }
        return bytes;
    }
    /// Puts memory to where it was `back` steps ago, 0 for the present. A value the paused game
    /// has changed itself since the last Record is left alone.
    void Show(int back) {
        std::unordered_map<std::uint64_t, std::array<std::uint32_t, PieceValues>> wanted;
        // What an earlier Show changed goes back to the present, unless a step says otherwise.
        for (const auto& [key, changed] : touched) {
            std::memcpy(wanted[key].data(), &pages[key >> 8]->present[(key & 255) * PieceValues],
                        PieceValues * 4);
        }
        for (int i = 0; i < back && i < Steps(); ++i) {
            for (const Piece& piece : steps[steps.size() - 1 - i]) {
                wanted[Key(piece.page, piece.index)] = piece.before;
            }
        }
        for (const auto& [key, values] : wanted) {
            const Page& page = *pages[key >> 8];
            const int first = int(key & 255) * PieceValues;
            for (int i = 0; i < PieceValues; ++i) {
                auto& value = *reinterpret_cast<std::uint32_t*>(page.at + (first + i) * 4);
                const std::uint32_t present = page.present[first + i];
                const auto known = touched.find(key);
                const bool ours = known != touched.end() && (known->second >> i & 1);
                if (!page.values[first + i] || (!ours && (values[i] == present || value != present))) {
                    continue;
                }
                value = values[i];
                touched[key] |= std::uint16_t(1u << i);
            }
        }
        shown = back;
        if (back == 0) {
            touched.clear();
        }
    }

private:
    static constexpr int PieceValues = 16, Pieces = Watch::Values / PieceValues;
    struct Page {
        std::uintptr_t at = 0;
        std::uint64_t pieces = 0; ///< those with a watched value
        std::bitset<Watch::Values> values;
        std::array<std::uint32_t, Watch::Values> present;
    };
    struct Piece {
        std::uint32_t page, index;
        std::array<std::uint32_t, PieceValues> before;
    };
    using Step = std::vector<Piece>;

    static std::uint64_t Key(std::uint32_t page, std::uint32_t piece) noexcept {
        return std::uint64_t(page) << 8 | piece;
    }
    static void Fill(Page& page, const std::bitset<Watch::Values>& wanted) {
        page.values = wanted;
        for (int i = 0; i < Pieces; ++i) {
            bool any = false;
            for (int k = 0; k < PieceValues && !any; ++k) {
                any = wanted[i * PieceValues + k];
            }
            const std::uint64_t bit = std::uint64_t(1) << i;
            if (any && !(page.pieces & bit)) {
                std::memcpy(&page.present[i * PieceValues],
                            reinterpret_cast<const void*>(page.at + i * PieceValues * 4), PieceValues * 4);
            }
            page.pieces = any ? page.pieces | bit : page.pieces & ~bit;
        }
    }

    int limit;
    int shown = 0;
    std::vector<std::unique_ptr<Page>> pages;
    std::unordered_map<std::uintptr_t, std::uint32_t> index;
    std::deque<Step> steps;
    std::unordered_map<std::uint64_t, std::uint16_t> touched; ///< values that Show has changed
};

} // namespace PhotoRewind
