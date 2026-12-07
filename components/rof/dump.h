/**
 * @file dump.h
 * @brief Extracts a complete ROF archive to a new native directory.
 */

#ifndef NXR_ROF_DUMP_H
#define NXR_ROF_DUMP_H

#include "result.h"

#include <filesystem>

namespace XOS::Rof {

/**
 * @brief Extract every file and directory using bounded scratch space.
 * @param archive Native path to an immutable ROF archive.
 * @param destination New directory within an existing, trusted parent.
 * @return Success or an archive, filesystem or destination-collision error.
 * @details File contents and directory structure are staged before publication. An existing
 *          destination is preserved. Restored entries receive native default file metadata.
 * @throws std::bad_alloc If traversal or decompression storage cannot be allocated.
 * @throws std::filesystem::filesystem_error If a path cannot be converted to native encoding.
 */
[[nodiscard]] Result<void> DumpArchive(
    const std::filesystem::path& archive,
    const std::filesystem::path& destination);

}  // namespace XOS::Rof

#endif  // NXR_ROF_DUMP_H
