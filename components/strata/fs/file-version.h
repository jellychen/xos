/**
 * @file file-version.h
 * @brief Locator for a retained file entry across workspace renames.
 */

#ifndef STRATA_FS_FILE_VERSION_H
#define STRATA_FS_FILE_VERSION_H

#include "version.h"
#include "workspace.h"

namespace XOS::Strata {

/**
 * @brief Historical path and immutable metadata of one file in a retained workspace.
 */
struct FileVersion {
    /**
     * @brief Actual absolute name in this snapshot, possibly different from the live path.
     */
    std::string path_;

    /**
     * @brief Use snapshot_ for reads. Several views may share the same file revision.
     */
    Version info_;

    /**
     * @brief Workspace description and timestamp. Imported revisions have no description.
     */
    Snapshot snapshot_;
};

}

#endif
