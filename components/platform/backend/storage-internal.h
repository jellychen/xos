/**
 * @file storage-internal.h
 * @brief Declares native volume enumeration for the desktop backends.
 */

#ifndef NXR_PLATFORM_BACKEND_STORAGE_INTERNAL_H
#define NXR_PLATFORM_BACKEND_STORAGE_INTERNAL_H

#include "result.h"
#include "system/storage-volume-info.h"

namespace XOS::Platform::Internal {

/**
 * @brief Reads volume metadata from the native system provider.
 * @return The inventory visible to the caller or an enumeration error.
 */
[[nodiscard]] Result<std::vector<StorageVolumeInfo>> ReadNativeStorageVolumes();

}  // namespace XOS::Platform::Internal

#endif  // NXR_PLATFORM_BACKEND_STORAGE_INTERNAL_H
