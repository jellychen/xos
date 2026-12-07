/**
 * @file apple-system.h
 * @brief Reads system information and opens system destinations on Apple targets.
 */

#ifndef NXR_PLATFORM_BACKEND_APPLE_SYSTEM_H
#define NXR_PLATFORM_BACKEND_APPLE_SYSTEM_H

#include "backend-internal.h"

#import <Foundation/Foundation.h>
#include <sys/utsname.h>
#include <unistd.h>

namespace XOS::Platform::Internal {

/**
 * @brief Copies UTF-8 bytes into a Foundation string using ARC ownership.
 * @param value Borrowed bytes, which are read only during conversion.
 * @return The converted string, or nil for malformed UTF-8.
 */
inline NSString* AppleString(std::string_view value) {
    return [[NSString alloc] initWithBytes:value.data()
                                    length:value.size()
                                  encoding:NSUTF8StringEncoding];
}

/**
 * @brief Copies an absolute directory path reported by Foundation.
 * @param path Borrowed, null-terminated filesystem representation.
 * @return Owned path or an unavailable error.
 */
inline Result<std::filesystem::path> AppleDirectoryPath(const char* path) {
    if (path && *path) {
        std::filesystem::path result(path);
        if (result.is_absolute()) {
            return result;
        }
    }
    return Unavailable("The Apple directory is unavailable");
}

/**
 * @brief Looks up a Foundation directory in the selected domain without creating it.
 * @param location Foundation search path directory kind.
 * @param domain User or local system directory domain.
 * @return Absolute path reported by Foundation or an unavailable error.
 */
inline Result<std::filesystem::path> AppleSearchDirectory(
    NSSearchPathDirectory  location,
    NSSearchPathDomainMask domain = NSUserDomainMask) {
    @autoreleasepool {
        NSURL* url = [[NSFileManager.defaultManager URLsForDirectory:location
                                                           inDomains:domain] firstObject];
        return AppleDirectoryPath(url.fileSystemRepresentation);
    }
}

/**
 * @brief Resolves a directory in the Apple profile or application sandbox.
 * @param directory Portable directory to locate.
 * @return The native path or a support or availability error.
 */
inline Result<std::filesystem::path> AppleAppDirectory(Directory directory) {
    @autoreleasepool {
        switch (directory) {
        case Directory::TEMPORARY:
            return AppleDirectoryPath(NSTemporaryDirectory().fileSystemRepresentation);
        case Directory::HOME:           return AppleDirectoryPath(NSHomeDirectory().fileSystemRepresentation);
        case Directory::DOCUMENTS:      return AppleSearchDirectory(NSDocumentDirectory);
        case Directory::CACHE:          return AppleSearchDirectory(NSCachesDirectory);
        case Directory::LOCAL_APP_DATA:
        case Directory::DATA:           return AppleSearchDirectory(NSApplicationSupportDirectory);
        case Directory::CONFIGURATION:  {
            auto result = AppleSearchDirectory(NSApplicationSupportDirectory);
            if (auto* path = std::get_if<std::filesystem::path>(&result)) {
                *path /= "Config";
            }
            return result;
        }
        default: return Unsupported();
        }
    }
}

/**
 * @brief Combines uname architecture with Foundation version, processor count and uptime.
 * @param name Portable display name for the current Apple target.
 * @return The system snapshot, or a native error if uname fails.
 */
inline Result<SystemInfo> AppleSystemInfo(std::string name) {
    struct utsname kernel{};
    if (uname(&kernel) != 0) {
        return FileError({errno, std::generic_category()});
    }
    NSProcessInfo* process = NSProcessInfo.processInfo;
    const auto     version = process.operatingSystemVersion;
    return SystemInfo{
        std::move(name),
        std::to_string(version.majorVersion) + "." + std::to_string(version.minorVersion) + "." +
            std::to_string(version.patchVersion),
        kernel.machine,
        std::nullopt,
        static_cast<unsigned int>(process.activeProcessorCount),
        std::chrono::seconds(static_cast<std::int64_t>(process.systemUptime))};
}

/**
 * @brief Reads physical capacity and page size available to Apple applications.
 * @return Physical memory capacity and the native page size when available.
 */
inline MemoryInfo AppleMemoryCapacity() {
    MemoryInfo info{.total_bytes_ = NSProcessInfo.processInfo.physicalMemory};
    const auto pageSize = sysconf(_SC_PAGESIZE);
    if (pageSize > 0) {
        info.page_size_bytes_ = static_cast<std::uint64_t>(pageSize);
    }
    return info;
}

}  // namespace XOS::Platform::Internal

#endif  // NXR_PLATFORM_BACKEND_APPLE_SYSTEM_H
