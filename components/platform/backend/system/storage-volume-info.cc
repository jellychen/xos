/**
 * @file storage-volume-info.cc
 * @brief Dispatches volume inventory queries to the native backend.
 */

#include "storage-volume-info.h"
#include "../backend-internal.h"
#include "../storage-internal.h"

namespace XOS::Platform {

/**
 * @brief Enumerates volumes visible to the process.
 * @return Mount metadata or a platform support or availability error.
 */
Result<std::vector<StorageVolumeInfo>> Backend::GetStorageVolumes() const {
#if defined(NXR_PLATFORM_HAS_STORAGE_VOLUMES)
    return Internal::InvokeNative(Internal::ReadNativeStorageVolumes);
#else
    return Internal::Unsupported();
#endif
}

}  // namespace XOS::Platform
