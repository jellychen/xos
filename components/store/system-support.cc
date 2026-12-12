/**
 * @file system-support.cc
 * @brief Reports the local key-value storage capabilities available on the current system.
 */

#include "system-support.h"

namespace XOS::Store {

/**
 * @brief Report the current system and build's local key-value storage support.
 * @details Only builds with the LevelDB implementation expose native storage.
 * @return The component's system support level.
 */
XOS::SystemSupport IsCurrentSystemSupported() noexcept {
#if XOS_STORE_HAS_LEVELDB
    return SystemSupport::SUPPORTED;
#else
    return SystemSupport::UNSUPPORTED;
#endif
}

}  // namespace XOS::Store
