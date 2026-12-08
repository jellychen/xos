/**
 * @file proc-fields.h
 * @brief Borrows whitespace-delimited fields from records supplied by procfs.
 */

#ifndef NXR_PLATFORM_BACKEND_GENERIC_PROC_FIELDS_H
#define NXR_PLATFORM_BACKEND_GENERIC_PROC_FIELDS_H

#include "../../../../../common/strings/ascii.h"

#include <string_view>

namespace XOS::Platform::Internal {

/**
 * @brief Consumes the next kernel field without allocating or consulting the locale.
 * @param record Remaining portion of the record, whose storage must outlive the result.
 * @return The next field, or an empty view at the end.
 */
inline std::string_view NextProcField(std::string_view& record) noexcept {
    while (!record.empty() && XOS::Common::IsAsciiWhitespace(record.front())) {
        record.remove_prefix(1);
    }
    std::size_t length = 0;
    while (length < record.size() && !XOS::Common::IsAsciiWhitespace(record[length])) {
        ++length;
    }
    const auto field = record.substr(0, length);
    record.remove_prefix(length);
    return field;
}

}  // namespace XOS::Platform::Internal

#endif  // NXR_PLATFORM_BACKEND_GENERIC_PROC_FIELDS_H
