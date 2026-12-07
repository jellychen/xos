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
 * @brief Return a portable filesystem error.
 * @param error Error condition.
 * @return System-independent error code.
 */
inline std::error_code Error(std::errc error) noexcept {
    return std::make_error_code(error);
}

}  // namespace XOS::Common::Shutil::Detail

#endif  // COMMON_FILES_SHUTIL_DETAIL_H
