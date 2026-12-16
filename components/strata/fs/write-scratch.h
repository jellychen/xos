/**
 * @file write-scratch.h
 * @brief Optional storage for sparse, multi-page or multi-writer edits.
 */

#ifndef STRATA_FS_WRITE_SCRATCH_H
#define STRATA_FS_WRITE_SCRATCH_H

#include "database/record.h"
#include "dirty-page.h"
#include "edit-record.h"

#include <vector>

namespace XOS::Strata::Detail {

/**
 * @brief Cold state owned by a single buffered file until the transaction succeeds.
 */
struct WriteScratch {
    /**
     * @brief Extra writer descriptors beyond the two inline slots.
     */
    std::vector<int> others_;

    /**
     * @brief Multi-page coverage, including the promoted first page when nonempty.
     */
    std::vector<DirtyPage> dirty_;

    /**
     * @brief Sparse fragments in arrival order after the sorted prefix.
     */
    std::vector<EditRecord> edits_;
    std::size_t             sorted_ = 0;

    /**
     * @brief Fragment bytes or a continuation of the inline image.
     */
    Bytes inputs_;

    /**
     * @brief Latest input offset plus one per aligned cell and the indexed record count.
     */
    std::vector<std::uint32_t> cells_;
    std::size_t                indexed_ = 0;
};

}

#endif
