/**
 * @file import-store.cc
 * @brief Publishes and reads bounded STEP entries in a dedicated cache directory.
 * @details C++20 adaptation of SolidCraft STEP imports. See solid/NOTICE.
 */

#include "import-store.h"

#include "codec.h"
#include "import-deflate.h"
#include "base/io/mesh/inflate.h"

#include <algorithm>
#include <fstream>
#include <limits>
#include <mutex>
#include <tuple>
#include <vector>

namespace XOS::TS::Solid {
namespace {

namespace Fs = std::filesystem;

/**
 * @brief Only files with the converted STEP extension belong to this standalone store.
 */
constexpr std::string_view kExtension = ".step-import";

/**
 * @brief Maximum number of entries in a SolidCraft import cache.
 */
constexpr std::size_t kEntries = 500;

/**
 * @brief Serializes writers across cache handles, including copies of the same store.
 */
std::mutex writer;

/**
 * @brief Checks the full ASCII key before constructing a path.
 * @param key Caller key or directory entry stem.
 * @return True for exactly 64 hexadecimal digits.
 */
bool ValidKey(std::string_view key) noexcept {
    return key.size() == 64 && std::ranges::all_of(key, [](unsigned char c) {
               return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F');
           });
}

/**
 * @brief Rejects empty directories, embedded nulls and relative parent traversals.
 * @param directory Configured cache directory.
 * @return True when the directory can be passed to filesystem operations.
 */
bool ValidDirectory(const Fs::path& directory) {
    return !directory.empty() &&
           directory.native().find(Fs::path::value_type{}) == Fs::path::string_type::npos &&
           std::ranges::none_of(directory, [](const auto& part) { return part == ".."; });
}

/**
 * @brief Resolves a validated key only inside the configured directory.
 * @param directory Configured cache directory.
 * @param key Checked hexadecimal key.
 * @return Path of the corresponding converted STEP payload.
 */
Fs::path Entry(const Fs::path& directory, std::string_view key) {
    return directory / std::string(key).append(kExtension);
}

/**
 * @brief Evicts older entries in modification time and pathname order.
 * @param directory Dedicated STEP cache directory.
 * @param budget Maximum disk usage in bytes.
 * @return True when the published cache fits both limits.
 */
bool Prune(const Fs::path& directory, std::uintmax_t budget) {
    /*
     * Each tuple sorts first by modification time, then by path. Ignore links and
     * unrelated application files even when their stems resemble cache keys.
     */
    std::vector<std::tuple<Fs::file_time_type, Fs::path, std::uintmax_t>> entries;
    std::uintmax_t                                                        total = 0;
    for (const auto& file : Fs::directory_iterator(directory)) {
        const auto& path = file.path();
        if (path.extension() != kExtension || !ValidKey(path.stem().string()) ||
            !Fs::is_regular_file(file.symlink_status())) {
            continue;
        }
        const auto size = file.file_size();
        if (size > std::numeric_limits<std::uintmax_t>::max() - total) {
            return false;
        }
        entries.emplace_back(file.last_write_time(), path, size);
        total += size;
    }
    if (total <= budget && entries.size() <= kEntries) {
        return true;
    }
    std::ranges::sort(entries);
    auto count = entries.size();
    for (const auto& [time, path, size] : entries) {
        if (total <= budget && count <= kEntries) {
            break;
        }
        if (!Fs::is_regular_file(Fs::symlink_status(path)) || !Fs::remove(path)) {
            return false;
        }
        --count;
        total -= size;
    }
    return true;
}

}

/**
 * @brief Reads one complete stream within the geometry input budget.
 * @param key Entry name without extension.
 * @return Decompressed bytes on a hit, otherwise no value.
 */
std::optional<std::string> ImportStore::Read(std::string_view key) const noexcept {
    try {
        if (!ValidKey(key) || !ValidDirectory(directory_) ||
            !Fs::is_directory(Fs::symlink_status(directory_))) {
            return {};
        }
        const auto path = Entry(directory_, key);
        if (!Fs::is_regular_file(Fs::symlink_status(path))) {
            return {};
        }

        /*
         * Measure the open file so that a concurrent rename cannot pair the previous
         * entry size with the replacement stream.
         */
        std::ifstream        file(path, std::ios::binary | std::ios::ate);
        const std::streamoff size = file.tellg();
        if (size <= 0 || static_cast<std::uintmax_t>(size) > budget_ ||
            static_cast<std::uintmax_t>(size) > Detail::kMaxBytes || !file.seekg(0)) {
            return {};
        }
        std::string packed(static_cast<std::size_t>(size), '\0');
        if (!file.read(packed.data(), static_cast<std::streamsize>(size)) ||
            file.peek() != std::char_traits<char>::eof()) {
            return {};
        }
        auto result = XOS::TS::Detail::Model::InflateBounded(packed, Detail::kMaxBytes);

        /*
         * A failed timestamp update cannot invalidate an already decoded result.
         */
        std::error_code error;
        if (Fs::is_regular_file(Fs::symlink_status(path, error))) {
            Fs::last_write_time(path, Fs::file_time_type::clock::now(), error);
        }
        return result;
    } catch (...) {
        return {};
    }
}

/**
 * @brief Compresses before taking the publication lock and prunes after replacement.
 * @param key Entry name without extension.
 * @param bytes Opaque converted STEP bytes.
 * @return False for rejected paths, excessive data or failed disk operations.
 */
bool ImportStore::Write(std::string_view key, std::string_view bytes) const noexcept {
    try {
        if (!ValidKey(key) || !ValidDirectory(directory_) || bytes.size() > Detail::kMaxBytes ||
            budget_ < 2) {
            return false;
        }

        /*
         * Compressing first bounds disk use and keeps CPU work outside the writer lock.
         */
        const auto packed = Detail::DeflateImport(bytes);
        if (packed.size() > budget_ || packed.size() > Detail::kMaxBytes) {
            return false;
        }
        const auto            path = Entry(directory_, key);
        const std::lock_guard lock(writer);
        Fs::create_directories(directory_);
        if (!Fs::is_directory(Fs::symlink_status(directory_))) {
            return false;
        }
        const auto status = Fs::symlink_status(path);
        if (Fs::exists(status) && !Fs::is_regular_file(status)) {
            return false;
        }
        return Detail::Publish(packed, path) && Prune(directory_, budget_);
    } catch (...) {
        return false;
    }
}

}
