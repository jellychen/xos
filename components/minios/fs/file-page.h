/**
 * @file file-page.h
 * @brief Shared cache record for one inode extent and its physical aliases.
 */
#ifndef MINIOS_FS_FILE_PAGE_H
#define MINIOS_FS_FILE_PAGE_H

#include <stdint.h>

namespace XOS::MiniOS::Detail {

/**
 * @brief A live mapping pins both the inode number and the cache frame.
 */
struct FilePage {
    unsigned  inode_;
    unsigned  offset_;
    uintptr_t frame_;
    FilePage* next_;
    FilePage* by_frame_;
};

}  // namespace XOS::MiniOS::Detail
#endif
