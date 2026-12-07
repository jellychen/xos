/**
 * @file pack.h
 * @brief Creates a ROF archive from a directory tree.
 */

#ifndef NXR_ROF_PACK_H
#define NXR_ROF_PACK_H

#include "result.h"

#include <filesystem>

namespace XOS::Rof {

/**
 * @brief Selects how regular file contents are stored.
 */
enum class Compression {
    /**
     * @brief Store every file as a contiguous uncompressed range.
     */
    NONE,

    /**
     * @brief Compress individual blocks with zlib when their contents become smaller.
     */
    ZLIB,
};

/**
 * @brief Archive the contents of a directory and atomically replace the destination.
 * @param source Native directory whose contents become the archive root. Keep this tree stable
 *        during packing.
 * @param destination Native destination path in an existing directory outside the source tree.
 * @param compression Requested compression mode.
 * @return Success or an input, filesystem or compression error.
 * @throws std::bad_alloc If index or block storage cannot be allocated.
 * @throws std::filesystem::filesystem_error If a native path cannot be converted to UTF-8.
 * @details Ordinary files and directories are included. Source entries of other kinds fail
 *          the operation.
 */
[[nodiscard]] Result<void> PackDirectory(
    const std::filesystem::path& source,
    const std::filesystem::path& destination,
    Compression                  compression = Compression::ZLIB);

}  // namespace XOS::Rof

#endif  // NXR_ROF_PACK_H
