// SPDX-License-Identifier: GPL-2.0-or-later
// wipeout: the last seconds of chosen parts of memory, as an undo list: each step keeps what the
// changed pieces held before. Works on plain addresses, so tests/test_photo_history.cpp needs no game.
#pragma once

#include <algorithm>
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

    struct Page {
        std::bitset<Values> values;
        std::bitset<Values> keep_addresses; ///< addresses among these stay as they are
        bool operator==(const Page&) const = default;
    };

    /// `whole`: with the addresses in it, for memory that only points into itself.
    void Add(std::uintptr_t at, std::uintptr_t size, bool whole = false) {
        for (std::uintptr_t a = at & ~std::uintptr_t(3); a < at + size;) {
            Page& page = pages[a & ~(PageBytes - 1)];
            do {
                page.values.set((a & (PageBytes - 1)) / 4);
                page.keep_addresses.set((a & (PageBytes - 1)) / 4, !whole);
                a += 4;
            } while (a < at + size && (a & (PageBytes - 1)));
        }
    }
    std::unordered_map<std::uintptr_t, Page> pages;
};

class History {
public:
    explicit History(int steps) : limit{steps} {}

    /// Watches these values from now on. What was watched before and still is keeps its past.
    void Set(const Watch& watch) {
        for (auto& page : pages) {
            const auto found = watch.pages.find(page->at);
            const auto wanted = found != watch.pages.end() ? found->second : Watch::Page{};
            if (page->watched != wanted) {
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
    /// Leaves this memory alone until the next Set: it belongs to something else by now.
    void Drop(std::uintptr_t at, std::uintptr_t size) {
        for (std::uintptr_t a = at & ~std::uintptr_t(3); a < at + size; a += 4) {
            if (const auto found = index.find(a & ~(Watch::PageBytes - 1)); found != index.end()) {
                pages[found->second]->watched.values.reset((a & (Watch::PageBytes - 1)) / 4);
            }
        }
    }
    /// Something new is in this memory: gives it the past of never having changed.
    void ForgetPast(std::uintptr_t at, std::uintptr_t size) {
        const std::uintptr_t end = at + size;
        while (at < end) {
            const std::uintptr_t start = at & ~(Watch::PageBytes - 1), stop = std::min(end, start + Watch::PageBytes);
            if (const auto found = index.find(start); found != index.end()) {
                const Page& page = *pages[found->second];
                const int from = int(at - start) / 4, to = int(stop - start) / 4;
                const auto key = [](const Piece& piece) { return Key(piece.page, piece.index); };
                for (Step& step : steps) {
                    auto piece = std::ranges::lower_bound(step, Key(found->second, from / PieceValues), {}, key);
                    for (; piece != step.end() && key(*piece) <= Key(found->second, (to - 1) / PieceValues); ++piece) {
                        const int first = int(piece->index) * PieceValues;
                        for (int i = std::max(from, first); i < std::min(to, first + PieceValues); ++i) {
                            piece->before[i - first] = page.present[i];
                        }
                    }
                }
            }
            at = stop;
        }
    }
    void Clear() {
        *this = History{limit};
    }
    /// One step: remembers what has changed since the last one. Without `all`, pages that have been
    /// still for a while take turns, so a change there can be found two steps late. Not those with
    /// links in them: all of these have to be of one moment.
    void Record(bool all = true) {
        constexpr int Still = 15, Turns = 3;
        ++turn;
        Step step;
        for (std::uint32_t p = 0; p < pages.size(); ++p) {
            Page& page = *pages[p];
            if (!all && !page.has_links && page.still >= Still && (p + turn) % Turns) {
                continue;
            }
            const std::size_t before = step.size();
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
            page.still = step.size() == before ? std::min(page.still + 1, Still) : 0;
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
    /// has changed itself since the last Record is left alone, but not in memory with links in it:
    /// that is put to the wanted moment as a whole.
    void Show(int back) {
        back = std::clamp(back, 0, Steps());
        // A step holds the values of its other side: those before it, or after it once it is undone.
        while (shown < back) {
            Step& step = steps[steps.size() - 1 - shown++];
            std::ranges::for_each(step, [this](Piece& piece) { Swap(piece); });
        }
        while (shown > back) {
            Step& step = steps[steps.size() - shown--];
            std::ranges::for_each(step, [this](Piece& piece) { Swap(piece); });
        }
        for (auto& page : pages) {
            if (page->has_links) {
                PutLinked(*page);
            }
            if (shown == 0) {
                page->ours.reset();
            }
        }
    }

private:
    static constexpr int PieceValues = 16, Pieces = Watch::Values / PieceValues;
    struct Page {
        std::uintptr_t at = 0;
        std::uint64_t pieces = 0; ///< those with a watched value
        Watch::Page watched;
        std::bitset<Watch::Values> ours; ///< put there by Show
        bool has_links = false;          ///< addresses go back, too
        int still = 0;                   ///< steps without a change, up to a limit
        std::array<std::uint32_t, Watch::Values> present; ///< or the moment that is shown
    };
    struct Piece {
        std::uint32_t page, index;
        std::array<std::uint32_t, PieceValues> before;
    };
    using Step = std::vector<Piece>;

    static std::uint64_t Key(std::uint32_t page, std::uint32_t piece) noexcept {
        return std::uint64_t(page) << 8 | piece;
    }
    void Swap(Piece& piece) {
        Page& page = *pages[piece.page];
        const int first = int(piece.index) * PieceValues;
        std::array<std::uint32_t, PieceValues> old;
        std::memcpy(old.data(), &page.present[first], PieceValues * 4);
        std::memcpy(&page.present[first], piece.before.data(), PieceValues * 4);
        const auto& values = piece.before;
        for (int i = 0; i < PieceValues; ++i) {
            auto& value = *reinterpret_cast<std::uint32_t*>(page.at + (first + i) * 4);
            const int pair = i & ~1;
            std::array<std::uint32_t, 2> memory; // the paused game can have put an address here
            std::memcpy(memory.data(), reinterpret_cast<const void*>(page.at + (first + pair) * 4), 8);
            if (!page.watched.values[first + i] || !page.watched.keep_addresses[first + i] || // see PutLinked
                (!page.ours[first + i] && (values[i] == old[i] || value != old[i])) ||
                IsAddress(&values[pair]) || IsAddress(&old[pair]) || IsAddress(memory.data())) {
                continue;
            }
            value = values[i];
            page.ours.set(first + i);
        }
        piece.before = old;
    }
    static void PutLinked(const Page& page) {
        auto* memory = reinterpret_cast<std::uint32_t*>(page.at);
        for (int i = 0; i < Watch::Values; ++i) {
            if (page.watched.values[i] && !page.watched.keep_addresses[i]) {
                memory[i] = page.present[i];
            }
        }
    }
    /// Of the game's program (0x800000000) or its memory (0x1000000000).
    static bool IsAddress(const std::uint32_t* pair) noexcept {
        return pair[0] >= 0x1000 && ((pair[1] == 0x8 && pair[0] < 0x2000000) || pair[1] == 0x10);
    }
    static void Fill(Page& page, const Watch::Page& wanted) {
        page.watched = wanted;
        page.has_links = (wanted.values & ~wanted.keep_addresses).any();
        for (int i = 0; i < Pieces; ++i) {
            bool any = false;
            for (int k = 0; k < PieceValues && !any; ++k) {
                any = wanted.values[i * PieceValues + k];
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
    unsigned turn = 0;
    std::vector<std::unique_ptr<Page>> pages;
    std::unordered_map<std::uintptr_t, std::uint32_t> index;
    std::deque<Step> steps;
};

} // namespace PhotoRewind
