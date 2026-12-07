/**
 * @file command-output.h
 * @brief Collects the output of an owned Linux system helper.
 */

#ifndef NXR_PLATFORM_BACKEND_IMPLS_LINUX_COMMAND_OUTPUT_H
#define NXR_PLATFORM_BACKEND_IMPLS_LINUX_COMMAND_OUTPUT_H

#include "../../result.h"

#include <sys/types.h>
#include <chrono>

namespace XOS::Platform::Internal {

/**
 * @brief Collects bounded output from a helper and releases its process and descriptor.
 * @param fd Owned nonblocking read end of the helper's output pipe.
 * @param child Process spawned by this backend, transferred to the collector.
 * @param timeout Maximum time spent collecting output and waiting for the child.
 * @param retainDiagnostics Whether helper output may be included in an exit error.
 * @return Complete output on success, or a portable error on failure or timeout.
 */
[[nodiscard]] Result<std::string> CollectLinuxCommandOutput(
    int                       fd,
    pid_t                     child,
    std::chrono::milliseconds timeout,
    bool                      retainDiagnostics = true);

}  // namespace XOS::Platform::Internal

#endif  // NXR_PLATFORM_BACKEND_IMPLS_LINUX_COMMAND_OUTPUT_H
