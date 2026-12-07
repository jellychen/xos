/**
 * @file file-timestamp.h
 * @brief Represents a file timestamp without limiting the range to 64-bit epoch nanoseconds.
 */

#ifndef NXR_OS_FILE_TIMESTAMP_H
#define NXR_OS_FILE_TIMESTAMP_H

#include <cstdint>

namespace XOS::OS {

/**
 * @brief Stores signed Unix seconds and a nonnegative nanosecond fraction.
 */
struct FileTimestamp {
    /**
     * @brief Whole seconds since the Unix epoch, rounded down.
     */
    std::int64_t seconds_ = 0;
    /**
     * @brief Fraction within the second, in the range 0 through 999999999.
     */
    std::uint32_t nanoseconds_ = 0;
};

}  // namespace XOS::OS

#endif  // NXR_OS_FILE_TIMESTAMP_H
