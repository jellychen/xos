/**
 * @file system-support.h
 * @brief Defines the common result of a component's platform support query.
 */

#ifndef COMMON_TYPES_SYSTEM_SUPPORT_H
#define COMMON_TYPES_SYSTEM_SUPPORT_H

namespace XOS {

/**
 * @brief Describes the component capabilities available on the current system and build.
 */
enum class SystemSupport {
    /**
     * @brief The component has an implementation for its main capabilities.
     */
    SUPPORTED,

    /**
     * @brief The component has a usable subset of its capabilities.
     */
    PARTIALLY_SUPPORTED,

    /**
     * @brief The component has no implementation for its primary operation.
     */
    UNSUPPORTED,
};

}  // namespace XOS

#endif  // COMMON_TYPES_SYSTEM_SUPPORT_H
