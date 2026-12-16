/**
 * @file file-edit.h
 * @brief Scoped positional reads and writes to a single uncommitted file revision.
 */

#ifndef STRATA_FS_FILE_EDIT_H
#define STRATA_FS_FILE_EDIT_H

#include "version.h"

#include <cstddef>
#include <vector>

namespace XOS::Strata {

namespace Detail {
class Engine;
struct WriteRun;
}

/**
 * @brief Borrowed by Volume::Edit for the callback thread only. Never retain this object.
 */
class FileEdit final {
public:

    /**
     * @brief Prevent copies of the borrowed edit.
     * @param other Live edit.
     */
    FileEdit(const FileEdit& other) = delete;

    /**
     * @brief Prevent reassignment of the borrowed edit.
     * @param other Live edit.
     */
    FileEdit& operator=(const FileEdit& other) = delete;

    /**
     * @brief Overwrite a range in the pending revision. Later writes take precedence.
     * @param buffer Source borrowed for this call, nullable for zero length.
     * @param count Number of source bytes.
     * @param offset Nonnegative byte position, independent of the descriptor cursor.
     * @return Bytes staged or minus one with errno. Durability follows the volume mode.
     */
    [[nodiscard]] std::int64_t Pwrite(const void* buffer, std::size_t count, std::int64_t offset);

    /**
     * @brief Read the current edit including pending writes on a read-write descriptor.
     * @param buffer Destination borrowed for this call, nullable for zero length.
     * @param count Available destination bytes.
     * @param offset Nonnegative byte position.
     * @return Bytes read, zero at end of file, or minus one with errno.
     */
    [[nodiscard]] std::int64_t Pread(void* buffer, std::size_t count, std::int64_t offset) const;

private:

    friend class Volume;
    friend class Detail::Engine;

    /**
     * @brief Borrow the locked file state until the synchronous callback exits.
     * @param engine Exclusive writer.
     * @param path Stable handle path.
     * @param info Original version with mutable logical length.
     * @param readable Allow positioned reads.
     * @param image Optional extracted cache entry.
     * @param run Per-file edits borrowed under the volume lock.
     */
    FileEdit(
        Detail::Engine&             engine,
        const std::string&          path,
        Version&                    info,
        bool                        readable,
        std::vector<unsigned char>* image,
        Detail::WriteRun&           run);

    /**
     * @brief Materialize dirty pages in the current transaction without publishing a new head.
     */
    void Flush();

    /**
     * @brief Merge a bounded run in logical page order while preserving overlapping writes.
     */
    void FlushRun() const;

    /**
     * @brief Record the first failure even if the caller ignores the return value.
     * @param error Positive errno code.
     * @return Always minus one.
     */
    int Fail(int error) const noexcept;

    /**
     * @brief Exclusive writer, stable file name and working metadata until callback completion.
     */
    Detail::Engine&    engine_;
    const std::string& path_;
    Version&           info_;
    Detail::WriteRun&  run_;

    /**
     * @brief Read permission inherited from the descriptor.
     */
    bool readable_;

    /**
     * @brief Complete live image when available, otherwise one sparse scratch page is used.
     */
    std::vector<unsigned char>* image_;

    /**
     * @brief Dirty scratch page number or minus one when the scratch space is available.
     */
    std::int64_t pending_ = -1;
};

}

#endif
