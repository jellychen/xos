/**
 * @file system-support.h
 * @brief Declares the SQLite storage support query.
 */

#ifndef XOS_STORE_DB_SYSTEM_SUPPORT_H
#define XOS_STORE_DB_SYSTEM_SUPPORT_H

#include "common/types/system-support.h"

#ifndef XOS_STORE_HAS_SQLITE
#if __has_include("sqlite-backend.h")
#include "sqlite-backend.h"
#elif defined(__wasm__) || defined(__wasi__) || defined(__EMSCRIPTEN__) || \
    (defined(__STDC_HOSTED__) && !__STDC_HOSTED__)
#define XOS_STORE_HAS_SQLITE 0
#endif
#endif

namespace XOS::Db {

/**
 * @brief Query the SQLite storage capabilities of the current system and build.
 * @details The query does not open devices or request permissions.
 * @return SUPPORTED with the native SQLite backend, otherwise UNSUPPORTED.
 */
[[nodiscard]] XOS::SystemSupport IsCurrentSystemSupported() noexcept;

}  // namespace XOS::Db

#endif  // XOS_STORE_DB_SYSTEM_SUPPORT_H
