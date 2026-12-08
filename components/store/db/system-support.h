/**
 * @file system-support.h
 * @brief Declares the SQLite storage support query.
 */

#ifndef XOS_STORE_DB_SYSTEM_SUPPORT_H
#define XOS_STORE_DB_SYSTEM_SUPPORT_H

#include "common/types/system-support.h"

namespace XOS::Db {

/**
 * @brief Query the SQLite storage capabilities of the current system and build.
 * @details The query does not open devices or request permissions.
 * @return The component's system support level.
 */
[[nodiscard]] XOS::SystemSupport IsCurrentSystemSupported() noexcept;

}  // namespace XOS::Db

#endif  // XOS_STORE_DB_SYSTEM_SUPPORT_H
