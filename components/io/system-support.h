/**
 * @file system-support.h
 * @brief Declares the stream I/O support query.
 */

#ifndef XOS_IO_SYSTEM_SUPPORT_H
#define XOS_IO_SYSTEM_SUPPORT_H

#include "common/types/system-support.h"

namespace XOS::IO {

/**
 * @brief Query the file and descriptor backend without opening files or requesting permissions.
 * @details Memory streams, buffering, and codecs are available independently of this status.
 * @return SUPPORTED for native files, PARTIALLY_SUPPORTED for runtime-provided WebAssembly
 *         files, or UNSUPPORTED when no file backend is available.
 */
[[nodiscard]] XOS::SystemSupport IsCurrentSystemSupported() noexcept;

}  // namespace XOS::IO

#endif  // XOS_IO_SYSTEM_SUPPORT_H
