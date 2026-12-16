/**
 * @file target.h
 * @brief Select native mapping and wait implementations by the target ABI.
 */

#ifndef XOS_SME_PLATFORM_TARGET_H
#define XOS_SME_PLATFORM_TARGET_H

#if defined(_WIN32) && !defined(__CYGWIN__) && !defined(XOS_SME_PORTABLE)
#define XOS_SME_WINDOWS 1
#elif !defined(XOS_SME_PORTABLE) && !defined(__wasi__) && !defined(__EMSCRIPTEN__) && \
    (defined(__unix__) || defined(__APPLE__) || defined(__HAIKU__) || defined(__QNXNTO__))
#define XOS_SME_POSIX 1
#endif

#endif  // XOS_SME_PLATFORM_TARGET_H
