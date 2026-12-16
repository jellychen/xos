/**
 * @file item.h
 * @brief Associate one FSKit object with a mount-scoped Strata identity.
 */

#ifndef STRATA_PLATFORM_MACOS_NATIVE_EXTENSION_ITEM_H
#define STRATA_PLATFORM_MACOS_NATIVE_EXTENSION_ITEM_H

#import <FSKit/FSKit.h>

/**
 * @brief FSKit item retained by the volume from lookup through reclaim.
 */
@interface NXRStrataItem : FSItem {
@public
    /**
     * @brief Stable mount-scoped identifier, independent of the current path.
     */
    uint64_t identity_;

    /**
     * @brief Directories do not need file descriptors for open and close.
     */
    BOOL directory_;
}
@end

#endif
