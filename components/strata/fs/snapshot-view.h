/**
 * @file snapshot-view.h
 * @brief Read a retained workspace without changing the active version.
 */

#ifndef STRATA_FS_SNAPSHOT_VIEW_H
#define STRATA_FS_SNAPSHOT_VIEW_H

#include "dev.h"

#include <span>

namespace XOS::Strata::Dev {

/**
 * @brief Lightweight read-only selector borrowing a volume and an immutable snapshot ID.
 * @details The workspace must outlive the view. It does not pin expired snapshots.
 * Always use the path that existed at the chosen version.
 */
class SnapshotView {
public:

    /**
     * @brief Select one retained snapshot. Each operation validates retention.
     * @param volume Borrowed source volume.
     * @param version Positive workspace snapshot ID.
     */
    SnapshotView(const Volume& volume, std::int64_t version) noexcept
        : volume_(volume), version_(version) {
    }

    /**
     * @brief Inspect file or directory metadata at this snapshot.
     * @param path Absolute historical path.
     * @param info Receives the versioned metadata.
     * @return SUCCESS or a lookup error, including NOT_FOUND for expired versions.
     */
    [[nodiscard]] Status Stat(const std::string& path, Version& info) const {
        return volume_.StatVersion(path, version_, info) == 0 ? Status::SUCCESS : Detail::Failure();
    }

    /**
     * @brief List historical directory entries.
     * @param path Absolute historical directory path.
     * @param names Receives the entry names.
     * @return SUCCESS or a lookup error.
     */
    [[nodiscard]] Status List(const std::string& path, std::vector<std::string>& names) const {
        return volume_.ReaddirVersion(path, version_, names) == 0 ? Status::SUCCESS
                                                                  : Detail::Failure();
    }

    /**
     * @brief Follow the identity present at this path across all retained renames.
     * @param path Historical name, even if a different file now uses it.
     * @param versions Receives newest-first versions of this identity.
     * @return SUCCESS or a lookup error. Never falls back to a live replacement.
     */
    [[nodiscard]] Status GetFileHistory(const std::string& path, std::vector<FileVersion>& versions)
        const {
        if (version_ <= 0) {
            return Status::INVALID_ARGUMENT;
        }
        return volume_.FileHistory(path, version_, versions) == 0 ? Status::SUCCESS
                                                                  : Detail::Failure();
    }

    /**
     * @brief Read a bounded historical byte range without allocating a full file image.
     * @param path Absolute historical file path.
     * @param output Borrowed destination.
     * @param copied Receives the transferred count, zero on error or EOF.
     * @param offset Nonnegative logical position.
     * @return SUCCESS or a lookup or storage error.
     */
    [[nodiscard]] Status Read(
        const std::string&       path,
        std::span<unsigned char> output,
        std::size_t&             copied,
        std::int64_t             offset = 0) const {
        const auto result =
            volume_.PreadVersion(path, version_, output.data(), output.size(), offset);
        copied = result < 0 ? 0 : static_cast<std::size_t>(result);
        return result < 0 ? Detail::Failure() : Status::SUCCESS;
    }

    /**
     * @brief Load a complete historical file into the caller's reusable buffer.
     * @param path Absolute historical file path.
     * @param bytes Receives the complete image, empty on error.
     * @param limit Maximum permitted allocation in bytes. Use Read for larger files.
     * @return SUCCESS, TOO_LARGE if the limit was exceeded or a storage error.
     */
    [[nodiscard]] Status ReadFile(
        const std::string&          path,
        std::vector<unsigned char>& bytes,
        std::size_t                 limit = Options::default_cache_bytes_) const;

    /**
     * @brief Stream a plaintext copy into a new file on the host.
     * @param path Absolute historical file path.
     * @param destination Host path which must not exist.
     * @return SUCCESS or a lookup or export error.
     */
    [[nodiscard]] Status ExportFile(
        const std::string&           path,
        const std::filesystem::path& destination) const;

private:

    /**
     * @brief Borrowed source of all historical reads.
     */
    const Volume& volume_;

    /**
     * @brief Exact snapshot selector, independent of the live workspace.
     */
    std::int64_t version_;
};

}

#endif
