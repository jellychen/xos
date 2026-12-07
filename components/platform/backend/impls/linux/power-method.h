/**
 * @file power-method.h
 * @brief Identifies login manager methods for a Linux power action.
 */

#ifndef NXR_PLATFORM_BACKEND_LINUX_POWER_METHOD_H
#define NXR_PLATFORM_BACKEND_LINUX_POWER_METHOD_H

namespace XOS::Platform::Internal {

/**
 * @brief Pairs a logind authorization query with its power action.
 */
struct PowerMethod {
    /**
     * @brief Name of the logind capability method.
     */
    const char* query_;
    /**
     * @brief Name of the logind action method.
     */
    const char* action_;
};

}  // namespace XOS::Platform::Internal

#endif  // NXR_PLATFORM_BACKEND_LINUX_POWER_METHOD_H
