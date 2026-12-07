/**
 * @file storage.cc
 * @brief Reads and writes checked multi-file payloads without materializing padding.
 */

#include "storage.h"

#include <algorithm>
#include <stdexcept>

namespace XOS::Torrent::Detail {

namespace fs = std::filesystem;

/** @brief Keeps the destination and borrows the validated file map. */
Storage::Storage(const Metainfo& meta, const fs::path& root)
    : meta_(meta), root_(fs::absolute(root)) {
    if (root.empty()) {
        throw std::invalid_argument("Torrent destination must be nonempty");
    }
}

/** @brief Finds the rightmost file starting at or before the offset. */
std::size_t Storage::Locate(std::int64_t offset) const {
    const auto entry = std::upper_bound(
        meta_.files_.begin(), meta_.files_.end(), offset, [](std::int64_t value, const File& file) {
            return value < file.offset_;
        });
    return static_cast<std::size_t>(entry - meta_.files_.begin() - 1);
}

/** @brief Rejects links and special files below the destination. */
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
            throw std::runtime_error("Torrent destination contains a link or incompatible file");
        }
    }
    return root_ / file.path_;
}

/** @brief Opens a regular file without truncating data already present. */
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
            throw std::runtime_error("Cannot flush torrent destination file");
        }
    }
    open_index_ = static_cast<std::size_t>(-1);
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
            throw std::runtime_error("Cannot create torrent destination file");
        }
    }
    stream_.open(
        path, std::ios::binary | std::ios::in | (write ? std::ios::out : std::ios::openmode{}));
    if (!stream_) {
        if (write) {
            throw std::runtime_error("Cannot open torrent destination file for writing");
        }
        return false;
    }
    open_index_ = index;
    writable_   = write;
    return true;
}

/** @brief Slices a read across the mapped files and zero padding. */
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
        } else if (
            !Open(index, false) ||
            !stream_.seekg(relative).read(bytes.data(), static_cast<std::streamsize>(count))) {
            return false;
        }
        offset += static_cast<std::int64_t>(count);
        bytes = bytes.subspan(count);
    }
    return true;
}

/** @brief Slices verified output across the mapped files and skips logical padding. */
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
            if (!Open(index, true) ||
                !stream_.seekp(relative).write(bytes.data(), static_cast<std::streamsize>(count))) {
                throw std::runtime_error("Cannot write verified torrent piece");
            }
            written += static_cast<std::int64_t>(count);
        }
        offset += static_cast<std::int64_t>(count);
        bytes = bytes.subspan(count);
    }
    return written;
}

/** @brief Flushes all writes and materializes any empty payload files. */
void Storage::Finish() {
    const std::lock_guard lock(mutex_);
    if (stream_.is_open()) {
        stream_.clear();
        stream_.close();
        if (stream_.fail()) {
            throw std::runtime_error("Cannot finalize torrent destination");
        }
    }
    open_index_ = static_cast<std::size_t>(-1);
    for (const auto& file : meta_.files_) {
        if (file.padding_) {
            continue;
        }
        const auto path = CheckPath(file);
        if (file.size_ == 0 && !fs::exists(path)) {
            fs::create_directories(path.parent_path());
            std::ofstream create(path, std::ios::binary | std::ios::app);
            if (!create) {
                throw std::runtime_error("Cannot create empty torrent file");
            }
        } else if (fs::file_size(path) != static_cast<std::uintmax_t>(file.size_)) {
            fs::resize_file(path, static_cast<std::uintmax_t>(file.size_));
        }
    }
}

/** @brief Counts real payload bytes in a logical byte range. */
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
