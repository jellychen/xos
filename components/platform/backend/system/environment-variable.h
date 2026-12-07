/**
 * @file environment-variable.h
 * @brief Describes an owned entry in a process environment snapshot.
 */

#ifndef NXR_PLATFORM_BACKEND_SYSTEM_ENVIRONMENT_VARIABLE_H
#define NXR_PLATFORM_BACKEND_SYSTEM_ENVIRONMENT_VARIABLE_H

#include <string>

namespace XOS::Platform {

/**
 * @brief Stores a variable in UTF-8 on Windows and as native bytes on POSIX.
 */
struct EnvironmentVariable {
    /**
     * @brief Name with its original spelling.
     */
    std::string name_;
    /**
     * @brief Value including any equal signs or whitespace, possibly empty.
     */
    std::string value_;
};

}  // namespace XOS::Platform

#endif  // NXR_PLATFORM_BACKEND_SYSTEM_ENVIRONMENT_VARIABLE_H
