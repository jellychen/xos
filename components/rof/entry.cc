/**
 * @file entry.cc
 * @brief Converts an indexed entry to owning public metadata.
 */

#include "entry.h"
#include "path.h"

namespace XOS::Rof::Detail {

/**
 * @brief Create an owning metadata snapshot from an indexed entry.
 * @param path Archive-relative path from which to take the basename.
 * @return Metadata and UTF-8 basename.
 * @throws std::bad_alloc If the basename cannot be allocated.
 */
FileInfo Entry::GetInfo(std::string_view path) const {
    return {
        .name_          = std::string(BaseName(path)),
        .size_          = size_,
        .modified_      = modified_,
        .is_directory_  = kind_ == StorageKind::DIRECTORY,
        .is_compressed_ = kind_ == StorageKind::BLOCKS,
    };
}

}  // namespace XOS::Rof::Detail
