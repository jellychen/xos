/**
 * @file file-view.h
 * @brief File reservations independent of descriptors and resident pages.
 */

#ifndef MINIOS_FS_FILE_VIEW_H
#define MINIOS_FS_FILE_VIEW_H

#include "fs/node.h"

#include <stddef.h>

namespace XOS::MiniOS::Detail {

/**
 * @brief One inode reference per mapping. Holes remain holes after partial unmap.
 * @details The snapshot arena bounds the pages that can ever become backed.
 * Pages beyond this limit keep the ordinary permanent SIGBUS marker.
 */
struct FileView {
    static_assert(kStorageBytes <= 64 * kFileBlock);

    /**
     * @brief Next reservation in the same address space.
     */
    FileView* next_;

    /**
     * @brief Virtual base from which page indices are measured.
     */
    uintptr_t start_;

    /**
     * @brief One bit per page still covered after partial unmapping.
     */
    uint64_t mask_;

    /**
     * @brief Inode retained independently of open descriptors.
     */
    unsigned inode_;

    /**
     * @brief File byte offset corresponding to the virtual base.
     */
    unsigned offset_;

    [[nodiscard]] bool Covers(uintptr_t page) const noexcept {
        const size_t index = (page - start_) / kFileBlock;
        return index < 64 && (mask_ & (uint64_t{1} << index));
    }

    /**
     * @brief Acquires a shared cache reference or a private snapshot after regrowth.
     * @param page Aligned virtual address covered by this reservation.
     * @param shared True for a cache alias, false for private storage.
     * @return One owned frame or zero if unavailable or past the file end.
     */
    [[nodiscard]] uintptr_t Load(uintptr_t page, bool shared) const noexcept;
};

/**
 * @brief Adds a view to an address space and pins its inode through unlink and close.
 */
[[nodiscard]] bool AddFileView(FileView*& head, const FileView& source) noexcept;

/**
 * @brief Removes page reservations in a virtual interval, releasing empty views.
 */
void RemoveFileViews(FileView*& head, uintptr_t start, size_t pages) noexcept;

}  // namespace XOS::MiniOS::Detail

#endif  // MINIOS_FS_FILE_VIEW_H
