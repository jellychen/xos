/**
 * @file run.h
 * @brief Physical location of one immutable B+ tree in the striped metadata stream.
 */

#ifndef STRATA_FS_METADATA_RUN_H
#define STRATA_FS_METADATA_RUN_H

#include "format.h"

namespace XOS::Strata::Detail::Metadata {

/**
 * @brief Contiguous leaves followed by successively smaller levels of separator pages.
 */
struct Run {
    /**
     * @brief First absolute page number, leaf count, total page count and root CRC32C.
     */
    unsigned first_ = 0, leaves_ = 0, pages_ = 0, checksum_ = 0;

    /**
     * @brief Return the exclusive physical high-water mark in the metadata stream.
     * @return Byte offset past this run.
     */
    Number End() const noexcept {
        return kPageBase + (Number(first_) + pages_) * kPageSize;
    }
};

/**
 * @brief Fit every tree reference and the active journal in one 512-byte descriptor.
 */
constexpr unsigned kRuns = 28;

}

#endif
