/**
 * @file cord_buffer.h
 * @brief Provides the upstream Abseil cord buffer API.
 */

#ifndef COMMON_STRINGS_CORD_BUFFER_H
#define COMMON_STRINGS_CORD_BUFFER_H

#include <absl/strings/cord_buffer.h>

namespace XOS::Common {

/**
 * @brief Owns writable storage that can be transferred into a cord.
 */
using absl::CordBuffer;

}  // namespace XOS::Common

#endif  // COMMON_STRINGS_CORD_BUFFER_H
