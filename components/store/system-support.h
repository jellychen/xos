/**
 * @file system-support.h
 * @brief Declares the local key-value storage support query.
 */

#ifndef XOS_STORE_SYSTEM_SUPPORT_H
#define XOS_STORE_SYSTEM_SUPPORT_H

#include "common/types/system-support.h"

#ifndef XOS_STORE_HAS_LEVELDB
#if __has_include("leveldb-backend.h")
#include "leveldb-backend.h"
#elif defined(__wasm__) || defined(__wasi__) || defined(__EMSCRIPTEN__) || \
    (defined(__STDC_HOSTED__) && !__STDC_HOSTED__)
#define XOS_STORE_HAS_LEVELDB 0
#endif
#endif

namespace XOS::Store {

/**
 * @brief Query the local key-value storage capabilities of the current system and build.
 * @details The query does not open devices or request permissions.
 * @return SUPPORTED with the native LevelDB backend, otherwise UNSUPPORTED.
 */
[[nodiscard]] XOS::SystemSupport IsCurrentSystemSupported() noexcept;

}  // namespace XOS::Store

#endif  // XOS_STORE_SYSTEM_SUPPORT_H
