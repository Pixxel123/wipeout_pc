// SPDX-FileCopyrightText: Copyright 2025 shadPS4 Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include "common/path_util.h"
#include "common/singleton.h"
#include "common/types.h"

#include <atomic>
#include <functional>
#include <string>
#include <thread>
#include <vector>

namespace Storage {

enum class BlobType : u32 {
    ShaderMeta,
    ShaderBinary,
    PipelineKey,
    ShaderProfile,
};

class DataBase {
public:
    static DataBase& Instance() {
        return *Common::Singleton<DataBase>::Instance();
    }

    /// gow3: while one that is on lives, the ShaderMeta and ShaderBinary saves queued are written
    /// straight to their final names, without the temporary file and the rename (WriteVector).
    /// Only for the first-start build of a fresh store (RebuildDiskShaders).
    class ScopedDirectShaderWrites {
    public:
        explicit ScopedDirectShaderWrites(bool on_) : on{on_} {
            if (on) {
                Instance().direct_shader_writes = true;
            }
        }
        ~ScopedDirectShaderWrites() {
            if (on) {
                Instance().direct_shader_writes = false;
            }
        }
        ScopedDirectShaderWrites(const ScopedDirectShaderWrites&) = delete;
        ScopedDirectShaderWrites& operator=(const ScopedDirectShaderWrites&) = delete;

    private:
        bool on;
    };

    void Open();
    void Close();
    [[nodiscard]] bool IsOpened() const {
        return opened;
    }
    void FinishPreload();
    /// gow3: removes every cached blob (an incompatible cache is rebuilt, not ignored).
    void Clear();

    bool Save(BlobType type, const std::string& name, std::vector<u8>&& data);
    bool Save(BlobType type, const std::string& name, std::vector<u32>&& data);

    void Load(BlobType type, const std::string& name, std::vector<u8>& data);
    void Load(BlobType type, const std::string& name, std::vector<u32>& data);
    /// gow3: deletes one blob, queued behind the writes already submitted (so a Save of the same
    /// name submitted earlier lands first and one submitted later is kept). No-op for the archive.
    void Remove(BlobType type, const std::string& name);
    /// gow3: waits until every save and remove submitted so far is on disk. Must not run
    /// alongside Close: a request queued after the IO thread stopped is never done.
    void Flush();

    /// gow3: `stop` returning true ends the walk early (background warm-up at exit).
    void ForEachBlob(BlobType type, const std::function<void(std::vector<u8>&& data)>& func,
                     const std::function<bool()>& stop = {});
    /// gow3: blobs are plain files written beside and renamed into place (direct shader writes
    /// excepted: no reader runs during them), so other threads may read them while the IO thread
    /// saves (the zip archive cannot).
    [[nodiscard]] bool ConcurrentReads() const;
    /// gow3: number of blobs ForEachBlob visits (the loading screen's total).
    size_t CountBlobs(BlobType type);
    /// gow3: names (without extension) of the blobs of `type`; empty for the zip archive.
    /// `listed`, when given, is set to whether the folder was listed (an open plain-file store
    /// whose folder could be read), so an empty result can be told from a failed listing.
    std::vector<std::string> ListBlobs(BlobType type, bool* listed = nullptr);
    /// gow3: the file that holds a blob; empty for the zip archive.
    [[nodiscard]] std::filesystem::path BlobPath(BlobType type, const std::string& name) const;

private:
    /// gow3: whether a save of `type` queued now is written directly (ScopedDirectShaderWrites).
    [[nodiscard]] bool DirectWrite(BlobType type) const;

    std::jthread io_worker{};
    std::filesystem::path cache_path{};
    bool opened{};
    std::atomic<bool> direct_shader_writes{};
};

} // namespace Storage
