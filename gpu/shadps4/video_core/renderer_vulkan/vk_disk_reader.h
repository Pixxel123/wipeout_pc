// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include <atomic>
#include <chrono>
#include <cstdio>
#include <functional>
#include <string>
#include <unordered_map>

#include "common/thread.h"
#include "video_core/renderer_vulkan/vk_async_compiler.h"

namespace Vulkan {

/// gow3: saved shaders and pipelines are read from the drive when a draw first needs them. A
/// drive that went to sleep answers after 35-90 ms (Steam Deck), and the game stood still that
/// long. Here a helper thread reads them first, so that the GPU thread's own read finds them in
/// the system's file cache. Used by the GPU thread only.
class DiskReader {
public:
    /// An awake drive answers well within this.
    static constexpr std::chrono::milliseconds MaxWait{4};

    /// Whether `name`, which `read` reads, can be read now without waiting for the drive. False:
    /// it has not answered yet; skip the draw, the next one asks again.
    bool Ready(const std::string& name, std::function<void()> read) {
        auto& job = jobs[name];
        const bool reading = job.Pending() || job.Start(reader, [this, read = std::move(read)] {
            read();
            asleep = false;
            return true;
        });
        // One wait per sleep: until the drive answers, other reads do not wait again.
        if (reading && !job.WaitFor(asleep ? std::chrono::milliseconds{0} : MaxWait)) {
            if (!skipped) {
                since = std::chrono::steady_clock::now();
            }
            asleep = true;
            ++skipped;
            return false;
        }
        if (skipped) {
            std::printf("DiskReader: the drive answered after %.1f ms more, %u draws skipped\n",
                        std::chrono::duration<double, std::milli>(
                            std::chrono::steady_clock::now() - since)
                            .count(),
                        skipped);
        }
        skipped = 0;
        jobs.erase(name);
        return true;
    }

    /// Set on the GPU thread while it builds the pipeline of a draw that may be skipped.
    static inline thread_local DiskReader* current = nullptr;

private:
    std::unordered_map<std::string, AsyncJob<bool>> jobs;
    std::atomic<bool> asleep = false;
    std::chrono::steady_clock::time_point since{}; // test
    unsigned skipped = 0;                          // test
    AsyncCompiler reader{1, 256,
                         [](unsigned) { Common::SetCurrentThreadName("gow3:DiskReader"); }};
};

} // namespace Vulkan
