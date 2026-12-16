/**
 * @file workspace-file.h
 * @brief Private LOG host stream backed by the shared extent directory.
 */

#ifndef STRATA_FS_WORKSPACE_FILE_H
#define STRATA_FS_WORKSPACE_FILE_H

#include "workspace-catalog.h"

#include <array>

namespace XOS::Strata::Detail {

/**
 * @brief An ordinary engine sees only this stream's bytes and exact logical EOF.
 */
struct WorkspaceFile {
    /**
     * @brief Native storage callback header. Must remain the first member.
     */
    sqlite3_file base_{};

    /**
     * @brief Shared directory, immutable identity, logical length and VFS ownership.
     */
    WorkspaceCatalog* catalog_;
    Number            id_, size_;
    bool              attached_ = false;

    /**
     * @brief Track writes since the previous barrier and the staged child root.
     */
    bool          writing_ = false;
    std::uint64_t target_  = 0;

    /**
     * @brief Release accounting for a stream abandoned after an I/O failure.
     */
    void Detach();

    /**
     * @brief Cache only positive mappings. Truncation invalidates all entries.
     */
    std::array<std::array<Number, 2>, 64> cache_{};

    /**
     * @brief Readers outside the catalog lock pin the current physical offsets.
     */
    std::atomic<unsigned> readers_{0};

    /**
     * @brief Initialize a stream while the containing directory is locked.
     * @param catalog Locked parent.
     * @param id Stable identity.
     * @param size Recovered host length or zero for a new workspace.
     */
    WorkspaceFile(WorkspaceCatalog& catalog, Number id, Number size) noexcept;

    /**
     * @brief Split a child request at the outer physical extent boundaries.
     * @param writing Select host writes or reads.
     * @param bytes Borrowed buffer for the synchronous call.
     * @param count Requested byte count.
     * @param offset Logical host position.
     * @return SQLite-compatible storage result.
     */
    int Transfer(bool writing, void* bytes, int count, Number offset);

#ifdef STRATA_NO_SQLITE
    /**
     * @brief Read cached mappings during a physical catalog commit.
     * @param bytes Destination overwritten on fallback.
     * @param count Requested length.
     * @param offset First logical byte.
     * @return Host status or SQLITE_NOTFOUND to retry under the directory lock.
     */
    int ReadView(void* bytes, int count, Number offset);
#endif

    /**
     * @brief Publish the exact virtual length after a committed shrink.
     * @param length New logical size.
     * @return SQLite-compatible storage result.
     */
    int Truncate(Number length);

    /**
     * @brief Order child writes and directory mappings before a root publication.
     * @return SQLite-compatible storage result.
     */
    int Sync();

    /**
     * @brief Check the VFS contract before allowing an outer atomic root publication.
     * @param file Host stream supplied by the directory.
     * @return True only for streams with transactional root slots.
     */
    static bool Joint(sqlite3_file* file) noexcept;

    /**
     * @brief Read, stage or repair one of the child root sectors in the parent transaction.
     * @param writing True for a write.
     * @param data Source or destination bytes.
     * @param count Number of bytes within the sector.
     * @param offset Absolute virtual offset within the first two sectors.
     * @return Host storage status.
     */
    int Root(bool writing, unsigned char* data, int count, Number offset);
};

}

#endif
