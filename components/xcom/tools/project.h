/**
 * @file project.h
 * @brief Scaffolds a standalone XCOM host and plugin project.
 */

#ifndef XOS_XCOM_TOOLS_PROJECT_H
#define XOS_XCOM_TOOLS_PROJECT_H

#include <filesystem>

namespace XOS::Xcom::Tools {

/**
 * @brief Generate a complete project from the installed XCOM starter.
 * @param destination New project directory.
 * @param sdk Explicit SDK directory, or empty to discover it from the environment or executable.
 * @param executable Native invocation path used to discover the installed SDK.
 * @throws std::exception If the SDK is missing, the destination exists or a filesystem call fails.
 */
void InitProject(
    const std::filesystem::path& destination,
    const std::filesystem::path& sdk,
    const std::filesystem::path& executable);

}  // namespace XOS::Xcom::Tools

#endif  // XOS_XCOM_TOOLS_PROJECT_H
