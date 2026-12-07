/**
 * @file archive-data.h
 * @brief Owns an archive mapping and its immutable path index.
 */

#ifndef NXR_ROF_DETAIL_ARCHIVE_DATA_H
#define NXR_ROF_DETAIL_ARCHIVE_DATA_H

#include "entry.h"
#include "common/files/mapped-file.h"

#include <string_view>
#include <unordered_map>
#include <vector>

namespace XOS::Rof::Detail {

/**
 * @brief Shared state populated during Archive::Open() and immutable after publication.
 */
struct ArchiveData {
    /**
     * @brief Stable mapped storage for indexed names and file payloads.
     */
    XOS::Common::MappedFile mapping_;

    /**
     * @brief Lookup by archive-relative path bytes borrowed from the mapping.
     */
    std::unordered_map<std::string_view, Entry> entries_;

    /**
     * @brief Pointers into the immutable path index, ordered by UTF-8 path bytes.
     */
    std::vector<const decltype(entries_)::value_type*> sorted_entries_;
};

}  // namespace XOS::Rof::Detail

#endif  // NXR_ROF_DETAIL_ARCHIVE_DATA_H
