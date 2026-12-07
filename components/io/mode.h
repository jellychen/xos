/**
 * @file mode.h
 * @brief Describes the validated mode of a native stream.
 */

#ifndef NXR_IO_MODE_H
#define NXR_IO_MODE_H

#include "types.h"

#include <string_view>

namespace XOS::IO {

/**
 * @brief Creation and access mode shared by raw and high-level opening functions.
 */
struct Mode {
    /**
     * @brief Primary action, one of r, w, a, or x.
     */
    char action_ = 'r';

    /**
     * @brief Whether both reads and writes were requested.
     */
    bool update_ = false;

    /**
     * @brief Whether bytes should be exposed directly.
     */
    bool binary_ = false;
};

/**
 * @brief Parse a file mode and reject duplicate or conflicting flags.
 * @param mode Combination of r, w, a, x, +, b, or t.
 * @return Validated access or invalid_argument.
 */
[[nodiscard]] Result<Mode> ParseMode(std::string_view mode) noexcept;

}  // namespace XOS::IO

#endif  // NXR_IO_MODE_H
