/**
 * @file capability.h
 * @brief Reports native operation availability using Python names.
 */

#ifndef NXR_OS_CAPABILITY_H
#define NXR_OS_CAPABILITY_H

#include <string_view>

namespace XOS::OS {

/**
 * @brief Identifies the additional argument form to query for an operation.
 */
enum class Capability {
    /**
     * @brief The operation itself with its ordinary arguments.
     */
    OPERATION,
    /**
     * @brief A descriptor in place of a pathname.
     */
    FILE_DESCRIPTOR,
    /**
     * @brief A pathname relative to an open directory descriptor.
     */
    DIRECTORY_DESCRIPTOR,
    /**
     * @brief An option to act on a symbolic link itself.
     */
    NO_FOLLOW_SYMLINKS,
    /**
     * @brief An option to check accessibility with effective user and group IDs.
     */
    EFFECTIVE_IDS,
};

/**
 * @brief Check whether this build provides a native operation.
 * @param name Operation spelling such as "getenv", "os.path.join", or "get_system_theme".
 * @param capability Operation or argument form to query.
 * @return True when the backend implements the named operation.
 * @details Filesystem capabilities and permissions can still vary for a particular path.
 *          A supported preference operation can require a desktop session or a host value.
 */
[[nodiscard]] bool Supports(
    std::string_view name,
    Capability       capability = Capability::OPERATION) noexcept;

}  // namespace XOS::OS

#endif  // NXR_OS_CAPABILITY_H
