/**
 * @file system-support.cc
 * @brief Reports the SQLite storage capabilities available on the current system.
 */

#include "system-support.h"

namespace XOS::Db {

/**
 * @brief Report the current system and build's SQLite storage support.
 * @details The build selects this capability together with the native ORM sources.
 * @return The component's system support level.
 */
XOS::SystemSupport IsCurrentSystemSupported() noexcept {
#if XOS_STORE_HAS_SQLITE
    return SystemSupport::SUPPORTED;
#else
    return SystemSupport::UNSUPPORTED;
#endif
}

}  // namespace XOS::Db
