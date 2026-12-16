/**
 * @file file-system.h
 * @brief Objective-C surface imported by the Swift extension entry point.
 */

#ifndef STRATA_PLATFORM_MACOS_NATIVE_EXTENSION_FILE_SYSTEM_H
#define STRATA_PLATFORM_MACOS_NATIVE_EXTENSION_FILE_SYSTEM_H

#import <FSKit/FSKit.h>

/**
 * @brief Represent exactly one URL resource as a single mounted volume.
 */
@interface NXRStrataFileSystem : FSUnaryFileSystem <FSUnaryFileSystemOperations>
@end

#endif
