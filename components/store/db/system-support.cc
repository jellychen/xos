/**
 * @file system-support.cc
 * @brief Reports the SQLite storage capabilities available on the current system.
 */

#include "system-support.h"

namespace XOS::Db {

/**
 * @brief Report the current system and build's SQLite storage support.
 * @details The linked SQLite implementation provides database operations on its target.
 * @return The component's system support level.
 */
XOS::SystemSupport IsCurrentSystemSupported() noexcept {
    return SystemSupport::SUPPORTED;
}

}  // namespace XOS::Db
