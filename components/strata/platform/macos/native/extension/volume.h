/**
 * @file volume.h
 * @brief FSKit volume backed by the containing app's open Strata engine.
 */

#ifndef STRATA_PLATFORM_MACOS_NATIVE_EXTENSION_VOLUME_H
#define STRATA_PLATFORM_MACOS_NATIVE_EXTENSION_VOLUME_H

#import <FSKit/FSKit.h>

/**
 * @brief Native FSKit volume with descriptor-backed positional I/O.
 */
@interface NXRStrataVolume
    : FSVolume <FSVolumeOperations, FSVolumeReadWriteOperations, FSVolumeOpenCloseOperations>

/**
 * @brief Take ownership of the local stream and validate the root.
 * @param socket Local connected descriptor consumed on all outcomes.
 * @param readOnly Reject mutations for a read-only resource.
 * @return Zero or a positive errno.
 */
- (int)Attach:(int)socket readOnly:(BOOL)readOnly;

@end

#endif
