/**
 * @file target.h
 * @brief Selects the local transport from the target compiler's system macros.
 */

#ifndef XOS_IPC_BACKEND_TARGET_H
#define XOS_IPC_BACKEND_TARGET_H

#if !defined(XOS_IPC_FORCE_UNSUPPORTED) && !defined(__EMSCRIPTEN__) && !defined(__wasi__) && \
    !defined(__wasm__) && (defined(__cpp_exceptions) || defined(_CPPUNWIND))
#if defined(XOS_IPC_PROBED_POSIX) || defined(XOS_IPC_SUNOS_NATIVE)
#define XOS_IPC_BACKEND_POSIX 1
#elif defined(_WIN32) && !defined(__CYGWIN__) && __has_include(<winapifamily.h>)
#include <winapifamily.h>
#if WINAPI_FAMILY_PARTITION(WINAPI_PARTITION_DESKTOP)
#define XOS_IPC_BACKEND_WINDOWS 1
#endif
#elif defined(__linux__) || defined(__APPLE__) || defined(__FreeBSD__) || defined(__NetBSD__) || \
    defined(__OpenBSD__) || defined(__DragonFly__)
#define XOS_IPC_BACKEND_POSIX 1
#endif
#endif

#endif  // XOS_IPC_BACKEND_TARGET_H
