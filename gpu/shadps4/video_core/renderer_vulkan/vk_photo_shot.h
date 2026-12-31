// SPDX-License-Identifier: GPL-2.0-or-later
// wipeout: whether the game's photo mode is open, and a photo with twice the width and height of the game's picture, 3840x2160. The game's finished
// picture is taken four times, the scene each time a part of a pixel further, and the pixels of the
// four become one picture. No Vulkan here, so tests/test_photo_shot.cpp runs without a device.
#pragma once

#include <algorithm>
#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <utility>
#include <vector>

namespace Vulkan::Photo {

/// The pause byte (runtime_wipeout_paused) is set in the pause menu and in photo mode; the game's
/// camera is one of photo mode's in photo mode only (runtime_wipeout_photo_open). Both together
/// open it, the end of the pause closes it. Shown() is false in the pause menu after it.
class Mode {
public:
    /// Once a frame, after its draws.
    void OnFrame(bool paused, bool photo_camera) noexcept {
        shown = paused && photo_camera;
        active = paused && (active || shown);
    }
    [[nodiscard]] bool Shown() const noexcept {
        return shown;
    }
    [[nodiscard]] bool Active() const noexcept {
        return active;
    }

private:
    bool shown = false;
    bool active = false;
};

class Shot {
public:
    static constexpr int Side = 2, Parts = Side * Side;
    static constexpr int Behind = 6; ///< frames at most the picture on the screen is behind the game
    enum class Step { None, Restart, Capture, Failed };

    void Start() noexcept {
        part = 0;
        state = State::Begin;
        frames = 0;
    }
    void Stop() noexcept {
        state = State::Idle;
    }
    [[nodiscard]] bool Active() const noexcept {
        return state != State::Idle;
    }
    [[nodiscard]] int Part() const noexcept {
        return part;
    }
    /// 0 to 1, for the player: a part takes the `all` frames the game blends, and some more.
    [[nodiscard]] float Progress(int all) const noexcept {
        return (float(part) + std::min(float(frames) / float(all + Behind + 2), 1.0f)) / Parts;
    }
    /// How far the scene moves on the screen for this part, in pixels of the picture: the middle of pixel x of
    /// part 0 then shows what is a quarter of a pixel left of it, that of part 1 a quarter right.
    [[nodiscard]] std::array<float, 2> Shift() const noexcept {
        if (!Active()) {
            return {};
        }
        return {0.25f - 0.5f * float(part % Side), 0.25f - 0.5f * float(part / Side)};
    }
    /// Once a frame. `finished`: the game has blended all frames of its picture. `taken`: the last
    /// Capture is done. Restart: the game is to begin its picture again.
    Step OnFrame(bool finished, bool taken) noexcept {
        if (!Active()) {
            return Step::None;
        }
        if (++frames > 900) {
            Stop();
            return Step::Failed;
        }
        switch (state) {
        case State::Begin:
            settled = 0;
            state = State::Blending;
            return Step::Restart;
        case State::Blending:
            settled = finished ? settled + 1 : 0;
            if (settled < Behind) {
                return Step::None;
            }
            state = State::Taking;
            return Step::Capture;
        case State::Taking:
            if (taken) {
                frames = 0;
                state = ++part < Parts ? State::Begin : State::Idle;
            }
            return Step::None;
        default:
            return Step::None;
        }
    }

private:
    enum class State { Idle, Begin, Blending, Taking };
    State state = State::Idle;
    int part = 0, settled = 0, frames = 0;
};

/// Which frames of the game's picture the ship is kept solid in (vk_photo_keep.h). The game's thread, whose
/// numbers these are, is a few frames ahead of the scene.
class Keeping {
public:
    enum class Step { None, Start, Keep };

    /// For each scene. `blends`: the game takes more frames, `count` of `all` so far.
    Step OnScene(bool blends, int count, int all) noexcept {
        left = blends ? Ahead : count >= all && left > 0 ? left - 1 : 0;
        const bool first = !std::exchange(keeps, left > 0) || count <= Ahead;
        return !keeps ? Step::None : first ? Step::Start : Step::Keep;
    }

private:
    static constexpr int Ahead = 4;
    int left = 0; ///< scenes, once the game has all
    bool keeps = false;
};

/// A photo is being taken: the presenter's picture is to have the size of the game's.
inline std::atomic<bool> whole_picture{false};
/// The width of the presenter's picture. The scene can have another one.
inline std::atomic<unsigned> picture_width{0};
[[nodiscard]] inline std::array<float, 2> ToScene(std::array<float, 2> shift, unsigned scene_width) noexcept {
    if (const unsigned width = picture_width.load(std::memory_order_relaxed)) {
        const float scale = float(scene_width) / float(width);
        shift[0] *= scale;
        shift[1] *= scale;
    }
    return shift;
}

/// The part the presenter is to take from the next frame, -1 for none.
inline std::atomic<int> wanted_part{-1};

/// Puts the RGBA pixels of `part` in their places in `whole`, Side times as wide and high.
inline void Weave(std::vector<std::uint8_t>& whole, const std::vector<std::uint8_t>& pixels,
                  std::size_t width, std::size_t height, int part) {
    constexpr std::size_t side = Shot::Side;
    whole.resize(width * height * side * side * 4);
    for (std::size_t y = 0; y < height; ++y) {
        const std::uint8_t* from = &pixels[y * width * 4];
        std::uint8_t* to =
            &whole[((y * side + part / side) * width * side + part % side) * 4];
        for (std::size_t x = 0; x < width; ++x, from += 4, to += side * 4) {
            std::memcpy(to, from, 4);
        }
    }
}

} // namespace Vulkan::Photo
