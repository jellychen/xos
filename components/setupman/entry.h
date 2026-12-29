/**
 * @file entry.h
 * @brief Describes one member of a destination archive.
 */

#ifndef XOS_SETUPMAN_ENTRY_H
#define XOS_SETUPMAN_ENTRY_H

#include "paths.h"

namespace XOS::SetupMan::Detail {

/**
 * @brief Map a source file to a UTF-8 package path during one build.
 */
struct Entry {
    /**
     * @brief Relative archive name. A trailing slash denotes an empty directory record.
     */
    std::string name_;

    /**
     * @brief Source path, unused for directory records.
     */
    fs::path source_;

    /**
     * @brief Whether the destination requires Unix execute permission.
     */
    bool executable_ = false;
};

}

#endif
