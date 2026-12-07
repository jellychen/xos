/**
 * @file storage.cc
 * @brief Reads and writes checked multi-file payloads without materializing padding.
 */

#include "storage.h"

#include <algorithm>
#include <set>
#include <stdexcept>
#include <system_error>

namespace XOS::Torrent::Detail {

namespace fs = std::filesystem;

namespace {

/**
 * @brief Process-wide set of payload paths held by active downloads or seeds.
 */
struct Targets {
    /**
     * @brief Serializes claims and releases across clients.
     */
    std::mutex mutex_;
    /**
     * @brief Canonical, case-folded top-level payload paths currently in use.
     */
    std::set<std::u8string> paths_;
};

/**
 * @brief Shares ownership checks across independently constructed client sessions.
 * @return The live path registry.
 */
Targets& ActiveTargets() {
    static Targets targets;
    return targets;
}

/**
 * @brief Resolves the caller's destination directory before accessing its children.
 * @param root Caller-selected destination.
 * @return Absolute path with the existing prefix resolved.
 */
fs::path ResolveRoot(const fs::path& root) {
    if (root.empty()) {
        throw std::invalid_argument("Torrent destination must be nonempty");
    }
    return fs::weakly_canonical(fs::absolute(root));
}

/**
 * @brief Exclusively claims the single file or top-level directory of a torrent.
 * @param root Resolved destination.
 * @param meta Validated metadata.
 * @return Registry key to release after closing storage.
 */
std::u8string ClaimTarget(const fs::path& root, const Metainfo& meta) {
    auto target = (root / *meta.files_.front().path_.begin()).generic_u8string();
    for (auto& byte : target) {
        if (byte >= u8'A' && byte <= u8'Z') {
            byte += u8'a' - u8'A';
        }
    }
    target += u8'/';
    auto&                 active = ActiveTargets();
    const std::lock_guard lock(active.mutex_);
    for (const auto& other : active.paths_) {
        if (target.starts_with(other) || other.starts_with(target)) {
            throw std::system_error(
                std::make_error_code(std::errc::device_or_resource_busy),
                "Torrent payload path is already in use");
        }
    }
    active.paths_.insert(target);
    return target;
}

/**
 * @brief Reports failed regular-file I/O using a standard error code.
 * @param operation File operation that failed.
 */
[[noreturn]] void FileError(const char* operation) {
    throw std::system_error(std::make_error_code(std::errc::io_error), operation);
}

}

/**
 * @brief Keeps the destination and borrows the validated file map.
 */
Storage::Storage(const Metainfo& meta, const fs::path& root)
    : meta_(meta), root_(ResolveRoot(root)), target_(ClaimTarget(root_, meta_)) {
}

/**
 * @brief Closes the stream before another transfer can claim this path.
 */
Storage::~Storage() {
    if (stream_.is_open()) {
        stream_.close();
    }
    auto&                 active = ActiveTargets();
    const std::lock_guard lock(active.mutex_);
    active.paths_.erase(target_);
}

/**
 * @brief Finds the rightmost file starting at or before the offset.
 */
std::size_t Storage::Locate(std::int64_t offset) const {
    const auto entry = std::upper_bound(
        meta_.files_.begin(), meta_.files_.end(), offset, [](std::int64_t value, const File& file) {
            return value < file.offset_;
        });
    return static_cast<std::size_t>(entry - meta_.files_.begin() - 1);
}

/**
 * @brief Rejects links and special files below the destination.
 */
fs::path Storage::CheckPath(const File& file) const {
    auto current = root_;
    for (auto part = file.path_.begin(); part != file.path_.end(); ++part) {
        current /= *part;
        std::error_code error;
        const auto      status = fs::symlink_status(current, error);
        if (error == std::errc::no_such_file_or_directory) {
            break;
        }
        if (error) {
            throw fs::filesystem_error("Inspect torrent path", current, error);
        }
        const bool last = std::next(part) == file.path_.end();
        if (last ? !fs::is_regular_file(status) : !fs::is_directory(status)) {
            throw fs::filesystem_error(
                "Torrent destination contains a link or incompatible file",
                current,
                std::make_error_code(std::errc::permission_denied));
        }
    }
    return root_ / file.path_;
}

/**
 * @brief Opens a regular file without truncating data already present.
 */
bool Storage::Open(std::size_t index, bool write) {
    if (!write && index == missing_index_) {
        return false;
    }
    if (index == open_index_ && (!write || writable_)) {
        stream_.clear();
        return true;
    }
    if (stream_.is_open()) {
        stream_.clear();
        stream_.close();
        if (stream_.fail()) {
            FileError("Flush torrent destination file");
        }
    }
    open_index_    = static_cast<std::size_t>(-1);
    stream_offset_ = -1;
    stream_.clear();
    const auto path = CheckPath(meta_.files_[index]);
    if (!fs::exists(path) && !write) {
        missing_index_ = index;
        return false;
    }
    if (index == missing_index_) {
        missing_index_ = static_cast<std::size_t>(-1);
    }
    if (write && !fs::exists(path)) {
        fs::create_directories(path.parent_path());
        std::ofstream create(path, std::ios::binary | std::ios::app);
        if (!create) {
            FileError("Create torrent destination file");
        }
    }
    stream_.open(
        path, std::ios::binary | std::ios::in | (write ? std::ios::out : std::ios::openmode{}));
    if (!stream_) {
        FileError("Open torrent destination file");
    }
    open_index_ = index;
    writable_   = write;
    return true;
}

/**
 * @brief Slices a read across the mapped files and zero padding.
 */
bool Storage::Read(std::int64_t offset, std::span<char> bytes) {
    const std::lock_guard lock(mutex_);
    while (!bytes.empty()) {
        const auto  index    = Locate(offset);
        const auto& file     = meta_.files_[index];
        const auto  relative = offset - file.offset_;
        const auto  count =
            static_cast<std::size_t>(std::min<std::int64_t>(file.size_ - relative, bytes.size()));
        if (file.padding_) {
            std::fill_n(bytes.data(), count, '\0');
        } else {
            if (!Open(index, false)) {
                return false;
            }
            // File streams require positioning whenever the access direction changes.
            if (writing_ || stream_offset_ != relative) {
                stream_.seekg(relative);
            }
            if (!stream_.read(bytes.data(), static_cast<std::streamsize>(count))) {
                stream_offset_ = -1;
                if (!stream_.eof() || stream_.bad()) {
                    FileError("Read torrent destination file");
                }
                return false;
            }
            stream_offset_ = relative + static_cast<std::int64_t>(count);
            writing_       = false;
        }
        offset += static_cast<std::int64_t>(count);
        bytes = bytes.subspan(count);
    }
    return true;
}

/**
 * @brief Slices verified output across the mapped files and skips logical padding.
 */
std::int64_t Storage::Write(std::int64_t offset, std::span<const char> bytes) {
    const std::lock_guard lock(mutex_);
    std::int64_t          written = 0;
    while (!bytes.empty()) {
        const auto  index    = Locate(offset);
        const auto& file     = meta_.files_[index];
        const auto  relative = offset - file.offset_;
        const auto  count =
            static_cast<std::size_t>(std::min<std::int64_t>(file.size_ - relative, bytes.size()));
        if (!file.padding_) {
            static_cast<void>(Open(index, true));
            if (!writing_ || stream_offset_ != relative) {
                stream_.seekp(relative);
            }
            if (!stream_.write(bytes.data(), static_cast<std::streamsize>(count))) {
                stream_offset_ = -1;
                FileError("Write verified torrent piece");
            }
            stream_offset_ = relative + static_cast<std::int64_t>(count);
            writing_       = true;
            written += static_cast<std::int64_t>(count);
        }
        offset += static_cast<std::int64_t>(count);
        bytes = bytes.subspan(count);
    }
    return written;
}

/**
 * @brief Flushes all writes and materializes any empty payload files.
 * @return Absolute path the caller can open after a successful download.
 */
fs::path Storage::Finish() {
    const std::lock_guard lock(mutex_);
    if (stream_.is_open()) {
        stream_.clear();
        stream_.close();
        if (stream_.fail()) {
            FileError("Finalize torrent destination");
        }
    }
    open_index_         = static_cast<std::size_t>(-1);
    const File* payload = nullptr;
    for (const auto& file : meta_.files_) {
        if (file.padding_) {
            continue;
        }
        payload         = &file;
        const auto path = CheckPath(file);
        if (file.size_ == 0 && !fs::exists(path)) {
            fs::create_directories(path.parent_path());
            std::ofstream create(path, std::ios::binary | std::ios::app);
            if (!create) {
                FileError("Create empty torrent file");
            }
        } else if (fs::file_size(path) != static_cast<std::uintmax_t>(file.size_)) {
            fs::resize_file(path, static_cast<std::uintmax_t>(file.size_));
        }
    }
    if (payload == nullptr) {
        // Padding-only metadata has no materialized file. Return the destination itself.
        fs::create_directories(root_);
        return root_;
    }
    return root_ / *payload->path_.begin();
}

/**
 * @brief Counts real payload bytes in a logical byte range.
 */
std::int64_t Storage::PayloadBytes(std::int64_t offset, std::size_t size) const {
    std::int64_t result = 0;
    while (size > 0) {
        const auto& file  = meta_.files_[Locate(offset)];
        const auto  count = static_cast<std::size_t>(
            std::min<std::int64_t>(file.offset_ + file.size_ - offset, size));
        if (!file.padding_) {
            result += static_cast<std::int64_t>(count);
        }
        offset += static_cast<std::int64_t>(count);
        size -= count;
    }
    return result;
}

}
