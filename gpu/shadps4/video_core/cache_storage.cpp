// SPDX-FileCopyrightText: Copyright 2025-2026 shadPS4 Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#include "common/elf_info.h"
#include "common/io_file.h"
#include "common/polyfill_thread.h"
#include "common/thread.h"
#include "core/emulator_settings.h"

#include "video_core/cache_storage.h"
#include "video_core/renderer_vulkan/vk_instance.h"
#include "video_core/renderer_vulkan/vk_pipeline_cache.h"

#include <miniz.h>

#include <atomic>
#include <chrono>
#include <cstdio>
#include <condition_variable>
#include <functional>
#include <future>
#include <memory>
#include <mutex>
#include <queue>

namespace {

std::mutex submit_mutex{};
std::atomic<u32> num_requests{}; // gow3: the IO thread decrements it without the submit lock
std::condition_variable_any request_cv{};
std::queue<std::packaged_task<void()>> req_queue{};
std::mutex m_request{};

mz_zip_archive zip_ar{};
bool ar_is_read_only{true};

// DIAG (never merged): store write timing, printed by DataBase::PrintWriteTimes.
using DiagClock = std::chrono::steady_clock;
std::atomic<u64> diag_files{}, diag_bytes{}, diag_open_ns{}, diag_write_ns{}, diag_close_ns{},
    diag_rename_ns{}, diag_write_req_ns{}, diag_io_busy_ns{};
u64 DiagNs(DiagClock::time_point a, DiagClock::time_point b) {
    return u64(std::chrono::duration_cast<std::chrono::nanoseconds>(b - a).count());
}

} // namespace

namespace Storage {

void ProcessIO(const std::stop_token& stoken) {
    Common::SetCurrentThreadName("shadPS4:PipelineCacheIO");

    while (!stoken.stop_requested()) {
        {
            std::unique_lock lk{submit_mutex};
            Common::CondvarWait(request_cv, lk, stoken, [&] { return num_requests != 0; });
        }

        if (stoken.stop_requested()) {
            break;
        }

        while (num_requests) {
            std::packaged_task<void()> request{};
            {
                std::scoped_lock lock{m_request};
                if (req_queue.empty()) {
                    continue;
                }
                request = std::move(req_queue.front());
                req_queue.pop();
            }

            if (request.valid()) {
                const auto diag_t0 = DiagClock::now();
                request();
                request.get_future().wait();
                diag_io_busy_ns += DiagNs(diag_t0, DiagClock::now());
            }

            --num_requests;
        }
    }
}

constexpr std::string GetBlobFileExtension(BlobType type) {
    switch (type) {
    case BlobType::ShaderMeta: {
        return "meta";
    }
    case BlobType::ShaderBinary: {
        return "spv";
    }
    case BlobType::PipelineKey: {
        return "key";
    }
    case BlobType::ShaderProfile: {
        return "bin";
    }
    default:
        UNREACHABLE();
    }
}

void DataBase::Open() {
    if (opened) {
        return;
    }

    const auto& game_info = Common::ElfInfo::Instance();

    using namespace Common::FS;
    if (EmulatorSettings.IsPipelineCacheArchived()) {
        mz_zip_zero_struct(&zip_ar);

        cache_path = GetUserPath(PathType::CacheDir) /
                     std::filesystem::path{game_info.GameSerial()}.replace_extension(".zip");

        if (!mz_zip_reader_init_file(&zip_ar, cache_path.string().c_str(),
                                     MZ_ZIP_FLAG_READ_ALLOW_WRITING) ||
            !mz_zip_validate_archive(&zip_ar, 0)) {
            LOG_INFO(Render, "Cache archive {} is not found or archive is corrupted",
                     cache_path.string().c_str());
            mz_zip_reader_end(&zip_ar);
            mz_zip_writer_init_file(&zip_ar, cache_path.string().c_str(), 0);
        }
    } else {
        cache_path = GetUserPath(PathType::CacheDir) / game_info.GameSerial();
        if (!std::filesystem::exists(cache_path)) {
            std::filesystem::create_directories(cache_path);
        }
    }

    io_worker = std::jthread{ProcessIO};
    opened = true;
}

void DataBase::Close() {
    if (!IsOpened()) {
        return;
    }

    io_worker.request_stop();
    io_worker.join();

    if (EmulatorSettings.IsPipelineCacheArchived()) {
        mz_zip_writer_finalize_archive(&zip_ar);
        mz_zip_writer_end(&zip_ar);
    }

    opened = false;
    LOG_INFO(Render, "Cache dumped");
}

template <typename T>
bool WriteVector(const BlobType type, std::filesystem::path&& path_, std::vector<T>&& v,
                 bool direct) {
    {
        auto request = std::packaged_task<void()>{[=]() {
            const auto diag_req_t0 = DiagClock::now();
            struct DiagReqGuard {
                DiagClock::time_point t0;
                ~DiagReqGuard() {
                    diag_write_req_ns += DiagNs(t0, DiagClock::now());
                }
            } diag_req_guard{diag_req_t0};
            diag_files += 1;
            diag_bytes += v.size() * sizeof(T);
            auto path{path_};
            path.replace_extension(GetBlobFileExtension(type));
            if (EmulatorSettings.IsPipelineCacheArchived()) {
                ASSERT_MSG(!ar_is_read_only,
                           "The archive is read-only. Did you forget to call `FinishPreload`?");
                if (!mz_zip_writer_add_mem(&zip_ar, path.string().c_str(), v.data(),
                                           v.size() * sizeof(T), MZ_BEST_COMPRESSION)) {
                    LOG_ERROR(Render, "Failed to add {} to the archive", path.string().c_str());
                }
            } else if (direct) {
                // gow3: only during the first-start build of a fresh store (no pipeline key, no
                // marker file; RebuildDiskShaders). A file an exit cuts here is then named by no
                // pipeline key and no start indexes it without a marker: the next start drops it
                // before any read, or reads no shader file. A write error ends the game (an exit);
                // a file not opened or written short is removed.
                using namespace Common::FS;
                bool written = false;
                const auto diag_t0 = DiagClock::now();
                auto diag_t1 = diag_t0;
                auto diag_t2 = diag_t0;
                {
                    const auto file = IOFile{path, FileAccessMode::Create};
                    diag_t1 = DiagClock::now();
                    written = file.IsOpen() && file.Write(v) == v.size();
                    diag_t2 = DiagClock::now();
                }
                // DIAG: the direct form has no rename (0); a failed write's remove is "other".
                diag_open_ns += DiagNs(diag_t0, diag_t1);
                diag_write_ns += DiagNs(diag_t1, diag_t2);
                diag_close_ns += DiagNs(diag_t2, DiagClock::now());
                if (!written) {
                    std::error_code error;
                    std::filesystem::remove(path, error);
                }
            } else {
                // gow3: write beside and rename into place, so a game that ends during the
                // write (the queue is not drained at exit) never leaves a truncated blob that
                // the next start would load.
                using namespace Common::FS;
                auto temp{path};
                temp += ".tmp";
                const auto diag_t0 = DiagClock::now();
                auto diag_t1 = diag_t0;
                auto diag_t2 = diag_t0;
                {
                    const auto file = IOFile{temp, FileAccessMode::Create};
                    diag_t1 = DiagClock::now();
                    const bool ok = file.IsOpen() && file.Write(v) == v.size();
                    diag_t2 = DiagClock::now();
                    if (!ok) {
                        diag_open_ns += DiagNs(diag_t0, diag_t1);
                        diag_write_ns += DiagNs(diag_t1, diag_t2);
                        return;
                    }
                }
                const auto diag_t3 = DiagClock::now();
                std::error_code error;
                std::filesystem::rename(temp, path, error);
                const auto diag_t4 = DiagClock::now();
                diag_open_ns += DiagNs(diag_t0, diag_t1);
                diag_write_ns += DiagNs(diag_t1, diag_t2);
                diag_close_ns += DiagNs(diag_t2, diag_t3);
                diag_rename_ns += DiagNs(diag_t3, diag_t4);
            }
        }};
        std::scoped_lock lock{m_request};
        req_queue.emplace(std::move(request));
    }

    std::scoped_lock lk{submit_mutex};
    ++num_requests;
    request_cv.notify_one();
    return true;
}

template <typename T>
void LoadVector(BlobType type, std::filesystem::path& path, std::vector<T>& v) {
    using namespace Common::FS;
    path.replace_extension(GetBlobFileExtension(type));
    if (EmulatorSettings.IsPipelineCacheArchived()) {
        int index{-1};
        index = mz_zip_reader_locate_file(&zip_ar, path.string().c_str(), nullptr, 0);
        if (index < 0) {
            LOG_WARNING(Render, "File {} is not found in the archive", path.string().c_str());
            return;
        }
        mz_zip_archive_file_stat stat{};
        mz_zip_reader_file_stat(&zip_ar, index, &stat);
        v.resize(stat.m_uncomp_size / sizeof(T));
        mz_zip_reader_extract_to_mem(&zip_ar, index, v.data(), stat.m_uncomp_size, 0);
    } else {
        const auto file = IOFile{path, FileAccessMode::Read};
        v.resize(file.GetSize() / sizeof(T));
        file.Read(v);
    }
}

void DataBase::Remove(BlobType type, const std::string& name) {
    if (!opened || EmulatorSettings.IsPipelineCacheArchived()) {
        return;
    }
    auto path = cache_path / name;
    path.replace_extension(GetBlobFileExtension(type));
    {
        auto request = std::packaged_task<void()>{[path] {
            std::error_code error;
            std::filesystem::remove(path, error);
        }};
        std::scoped_lock lock{m_request};
        req_queue.emplace(std::move(request));
    }
    std::scoped_lock lk{submit_mutex};
    ++num_requests;
    request_cv.notify_one();
}

u32 DataBase::PendingRequests() const {
    return num_requests.load();
}

void DataBase::PrintWriteTimes() const {
    const double ms = 1e-6;
    const u64 open_ns = diag_open_ns.exchange(0), write_ns = diag_write_ns.exchange(0),
              close_ns = diag_close_ns.exchange(0), rename_ns = diag_rename_ns.exchange(0),
              req_ns = diag_write_req_ns.exchange(0);
    const u64 other_ns = req_ns - std::min(req_ns, open_ns + write_ns + close_ns + rename_ns);
    std::printf("Precompile gap: store writes: %llu files, %.1f MB, open %.1f ms, write %.1f ms, "
                "close %.1f ms, rename %.1f ms, other %.1f ms; IO thread busy %.1f ms\n",
                static_cast<unsigned long long>(diag_files.exchange(0)),
                double(diag_bytes.exchange(0)) / (1024.0 * 1024.0), open_ns * ms, write_ns * ms,
                close_ns * ms, rename_ns * ms, other_ns * ms, diag_io_busy_ns.exchange(0) * ms);
}

void DataBase::Flush() {
    if (!opened) {
        return;
    }
    // ProcessIO takes each task's own future, so the wait goes through a promise of its own.
    auto done = std::make_shared<std::promise<void>>();
    auto finished = done->get_future();
    {
        auto request = std::packaged_task<void()>{[done] { done->set_value(); }};
        std::scoped_lock lock{m_request};
        req_queue.emplace(std::move(request));
    }
    {
        std::scoped_lock lk{submit_mutex};
        ++num_requests;
        request_cv.notify_one();
    }
    finished.wait();
}

bool DataBase::DirectWrite(BlobType type) const {
    return direct_shader_writes && (type == BlobType::ShaderMeta || type == BlobType::ShaderBinary);
}

bool DataBase::Save(BlobType type, const std::string& name, std::vector<u8>&& data) {
    if (!opened) {
        return false;
    }

    auto path = EmulatorSettings.IsPipelineCacheArchived() ? std::filesystem::path{name}
                                                           : cache_path / name;
    return WriteVector(type, std::move(path), std::move(data), DirectWrite(type));
}

bool DataBase::Save(BlobType type, const std::string& name, std::vector<u32>&& data) {
    if (!opened) {
        return false;
    }

    auto path = EmulatorSettings.IsPipelineCacheArchived() ? std::filesystem::path{name}
                                                           : cache_path / name;
    return WriteVector(type, std::move(path), std::move(data), DirectWrite(type));
}

void DataBase::Load(BlobType type, const std::string& name, std::vector<u8>& data) {
    if (!opened) {
        return;
    }

    auto path = EmulatorSettings.IsPipelineCacheArchived() ? std::filesystem::path{name}
                                                           : cache_path / name;
    return LoadVector(type, path, data);
}

void DataBase::Load(BlobType type, const std::string& name, std::vector<u32>& data) {
    if (!opened) {
        return;
    }

    auto path = EmulatorSettings.IsPipelineCacheArchived() ? std::filesystem::path{name}
                                                           : cache_path / name;
    return LoadVector(type, path, data);
}

size_t DataBase::CountBlobs(BlobType type) {
    const auto& ext = GetBlobFileExtension(type);
    size_t count = 0;
    if (EmulatorSettings.IsPipelineCacheArchived()) {
        const auto num_files = mz_zip_reader_get_num_files(&zip_ar);
        for (int index = 0; index < num_files; ++index) {
            std::array<char, MZ_ZIP_MAX_ARCHIVE_FILENAME_SIZE> file_name{};
            mz_zip_reader_get_filename(&zip_ar, index, file_name.data(), file_name.size());
            count += std::string{file_name.data()}.ends_with(ext);
        }
        return count;
    }
    std::error_code error;
    for (const auto& entry : std::filesystem::directory_iterator{cache_path, error}) {
        count += entry.path().extension().string().ends_with(ext);
    }
    return count;
}

std::vector<std::string> DataBase::ListBlobs(BlobType type, bool* listed) {
    std::vector<std::string> names;
    if (listed) {
        *listed = false;
    }
    if (!opened || EmulatorSettings.IsPipelineCacheArchived()) {
        return names;
    }
    const auto ext = "." + GetBlobFileExtension(type);
    std::error_code error;
    for (const auto& entry : std::filesystem::directory_iterator{cache_path, error}) {
        if (entry.path().extension() == ext) {
            names.push_back(entry.path().stem().string());
        }
    }
    if (listed) {
        *listed = !error;
    }
    return names;
}

bool DataBase::ConcurrentReads() const {
    return !EmulatorSettings.IsPipelineCacheArchived();
}

void DataBase::ForEachBlob(BlobType type, const std::function<void(std::vector<u8>&& data)>& func,
                           const std::function<bool()>& stop) {
    const auto& ext = GetBlobFileExtension(type);
    if (EmulatorSettings.IsPipelineCacheArchived()) {
        const auto num_files = mz_zip_reader_get_num_files(&zip_ar);
        for (int index = 0; index < num_files; ++index) {
            std::array<char, MZ_ZIP_MAX_ARCHIVE_FILENAME_SIZE> file_name{};
            file_name.fill(0);
            mz_zip_reader_get_filename(&zip_ar, index, file_name.data(), file_name.size());
            if (std::string{file_name.data()}.ends_with(ext)) {
                mz_zip_archive_file_stat stat{};
                mz_zip_reader_file_stat(&zip_ar, index, &stat);
                std::vector<u8> data(stat.m_uncomp_size);
                mz_zip_reader_extract_to_mem(&zip_ar, index, data.data(), data.size(), 0);
                func(std::move(data));
            }
        }
    } else {
        for (const auto& file_name : std::filesystem::directory_iterator{cache_path}) {
            if (stop && stop()) {
                return;
            }
            if (file_name.path().extension().string().ends_with(ext)) {
                using namespace Common::FS;
                const auto& file = IOFile{file_name, FileAccessMode::Read};
                if (file.IsOpen()) {
                    std::vector<u8> data(file.GetSize());
                    file.Read(data);
                    func(std::move(data));
                }
            }
        }
    }
}

void DataBase::Clear() {
    if (!opened || EmulatorSettings.IsPipelineCacheArchived()) {
        return;
    }
    std::error_code ec;
    u64 removed = 0;
    for (const auto& entry : std::filesystem::directory_iterator(cache_path, ec)) {
        if (entry.is_regular_file(ec) && std::filesystem::remove(entry.path(), ec)) {
            ++removed;
        }
    }
    LOG_WARNING(Render, "Pipeline cache cleared ({} files): it is rebuilt for this build", removed);
}

void DataBase::FinishPreload() {
    if (EmulatorSettings.IsPipelineCacheArchived()) {
        mz_zip_writer_init_from_reader(&zip_ar, cache_path.string().c_str());
        ar_is_read_only = false;
    }
}

} // namespace Storage
