/**
 * @file commands.h
 * @brief Declares ownership and execution of local Linux system helpers.
 */

#ifndef NXR_PLATFORM_BACKEND_LINUX_COMMANDS_H
#define NXR_PLATFORM_BACKEND_LINUX_COMMANDS_H

#include "../../result.h"

#include <sys/types.h>
#include <chrono>
#include <string_view>
#include <vector>

namespace XOS::Platform::Internal {

/**
 * @brief Runs a local system helper and collects its combined standard output and diagnostics.
 * @param name Executable to locate using the platform helper lookup.
 * @param arguments Arguments passed directly to the process.
 * @param timeout Maximum time to collect output and reap the command.
 * @return Captured output on success, or an error starting, reading or waiting for the helper.
 */
Result<std::string> RunLinuxCommand(
    std::string_view                name,
    const std::vector<std::string>& arguments,
    std::chrono::milliseconds       timeout = std::chrono::seconds(5));

/**
 * @brief Transfers a streaming subprocess and its output descriptor to an observer.
 */
struct LinuxCommandStream {
    /**
     * @brief Nonblocking descriptor for the child’s standard output.
     */
    int fd_;
    /**
     * @brief Unreaped child PID that initially identifies its private process group.
     */
    pid_t child_;
};

/**
 * @brief Starts a local helper whose output remains readable as events arrive.
 * @param name Local executable name.
 * @param arguments Arguments passed directly to the executable.
 * @return Owned pipe descriptor and child process ID, or an error.
 */
Result<LinuxCommandStream> StartLinuxCommandStream(
    std::string_view                name,
    const std::vector<std::string>& arguments);
/**
 * @brief Stops the captured helper's process group and reaps the original child.
 * @param child Unreaped PID returned by a captured helper launch, or a negative sentinel.
 */
void StopLinuxCommandStream(pid_t child);

/**
 * @brief Checks whether a local helper can be located for execution.
 * @param name Executable name to resolve.
 * @return True when the helper is available.
 */
bool HasLinuxCommand(std::string_view name);

/**
 * @brief Reads a clipboard helper's standard output independently of diagnostic messages.
 * @param name Local helper to run.
 * @param arguments Native arguments passed without shell interpretation.
 * @param timeout Time allowed to read the clipboard and reap the helper.
 * @return Exact output bytes or a portable command error.
 */
Result<std::string> RunLinuxClipboardReader(
    std::string_view                name,
    const std::vector<std::string>& arguments,
    std::chrono::milliseconds       timeout);

/**
 * @brief Runs a clipboard writer with anonymous file input and waits for its initial publication.
 * @param name Clipboard helper selected for the current display server.
 * @param arguments Arguments passed directly to the executable.
 * @param text Validated data supplied through standard input.
 * @return The helper's publication result.
 */
ActionResult RunLinuxClipboardWriter(
    std::string_view                name,
    const std::vector<std::string>& arguments,
    std::string_view                text);

}  // namespace XOS::Platform::Internal

#endif  // NXR_PLATFORM_BACKEND_LINUX_COMMANDS_H
