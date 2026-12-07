/**
 * @file procfs.h
 * @brief Shares Linux PID enumeration between process and port inspection.
 */

#ifndef NXR_OS_BACKEND_LINUX_PROCFS_H
#define NXR_OS_BACKEND_LINUX_PROCFS_H

#include "../../result.h"

#include <cstdint>
#include <string_view>
#include <vector>

namespace XOS::OS::Detail {

/**
 * @brief Consume a whitespace-separated procfs field without allocating.
 * @param text Remaining text, advanced past the field.
 * @return Borrowed first field or an empty view.
 */
inline std::string_view NextProcField(std::string_view& text) noexcept {
    const auto start = text.find_first_not_of(" \t\r\n");
    if (start == text.npos) {
        text = {};
        return {};
    }
    text.remove_prefix(start);
    const auto field = text.substr(0, text.find_first_of(" \t\r\n"));
    text.remove_prefix(field.size());
    return field;
}

/**
 * @brief Read the numeric process directories visible in procfs.
 * @return Positive visible PIDs or a procfs access error.
 */
Result<std::vector<std::int64_t>> ListProcPids();

}  // namespace XOS::OS::Detail

#endif  // NXR_OS_BACKEND_LINUX_PROCFS_H
