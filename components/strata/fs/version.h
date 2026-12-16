/**
 * @file version.h
 * @brief Persistent path history records.
 */

#ifndef STRATA_FS_VERSION_H
#define STRATA_FS_VERSION_H

#include "block.h"

#include <string>

namespace XOS::Strata {

/**
 * @brief One historical state. A zero mode denotes a tombstone.
 */
struct Version {
    /**
     * @brief Global monotonic transaction number.
     */
    std::int64_t version_ = 0;

    /**
     * @brief Logical length in bytes.
     */
    std::int64_t size_ = 0;

    /**
     * @brief Unix file type and permission bits.
     */
    int mode_ = 0;

    /**
     * @brief Publication time in Unix microseconds.
     */
    std::int64_t time_ = 0;

    /**
     * @brief Source revision for rollback or rename, zero for ordinary edits.
     */
    std::int64_t source_ = 0;

    /**
     * @brief Entry birth revision, preserved by rename and rollback. Root and legacy
     * directories have no recorded birth and use zero.
     */
    std::int64_t identity_ = 0;

    /**
     * @brief Public external key identifier. Empty for ordinary files.
     */
    std::string key_{};

    /**
     * @brief Legacy per-path retention field, kept for decoding older volume records.
     */
    std::int64_t retained_ = 0;

    /**
     * @brief Prior head of this path, including across rollback. It may have aged out.
     */
    std::int64_t parent_ = 0;

    /**
     * @brief Read-only view selector returned by History and StatVersion. Zero for live data.
     */
    std::int64_t snapshot_ = 0;
};

}

#endif
