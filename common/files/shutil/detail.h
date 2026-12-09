/**
 * @file detail.h
 * @brief Shares native path and error conventions across shutil operations.
 */

#ifndef COMMON_FILES_SHUTIL_DETAIL_H
#define COMMON_FILES_SHUTIL_DETAIL_H

#include "shutil.h"

namespace XOS::Common::Shutil::Detail {

using NativePath = std::filesystem::path;
using FileResult = Path::PathResult<NativePath>;

/**
 * @brief Search for an executable with an optional base for relative candidates.
 * @param command Executable name or qualified path.
 * @param mode Read, write and execute access mask.
 * @param searchPath Borrowed custom path list, or empty optional to use the environment.
 * @param directory Borrowed base for relative candidates, or null to keep them relative.
 * @return First matching candidate or no value.
 */
[[nodiscard]] std::optional<NativePath> WhichAt(
    Path::PathView                  command,
    int                             mode,
    std::optional<std::string_view> searchPath,
    const NativePath*               directory);

/**
 * @brief Return a portable filesystem error.
 * @param error Error condition.
 * @return System-independent error code.
 */
inline std::error_code Error(std::errc error) noexcept {
    return std::make_error_code(error);
}

}  // namespace XOS::Common::Shutil::Detail

#endif  // COMMON_FILES_SHUTIL_DETAIL_H
