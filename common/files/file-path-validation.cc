/**
 * @file file-path-validation.cc
 * @brief Validates filesystem paths for native APIs that require a terminated string.
 */

#include "util.h"

namespace XOS::Common {

/**
 * @brief Reject paths that would be empty or truncated by native path APIs.
 * @param path Path with the platform's native code-unit representation.
 * @return True if the full string can be passed to a native path API.
 */
bool IsValidFilePath(const std::filesystem::path& path) noexcept {
    const auto& native = path.native();
    return !native.empty() && native.find(std::filesystem::path::value_type{}) ==
                                  std::filesystem::path::string_type::npos;
}

}  // namespace XOS::Common
