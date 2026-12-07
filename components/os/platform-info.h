/**
 * @file platform-info.h
 * @brief Describes the identification fields returned by uname.
 */

#ifndef NXR_OS_PLATFORM_INFO_H
#define NXR_OS_PLATFORM_INFO_H

#include <string>

namespace XOS::OS {

/**
 * @brief Owns all five fields of the operating system's uname record.
 */
struct PlatformInfo {
    /**
     * @brief System name and network node name.
     */
    std::string system_, node_;
    /**
     * @brief Kernel release and version.
     */
    std::string release_, version_;
    /**
     * @brief Machine hardware identifier.
     */
    std::string machine_;
};

}  // namespace XOS::OS

#endif  // NXR_OS_PLATFORM_INFO_H
