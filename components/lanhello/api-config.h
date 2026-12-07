/**
 * @file api-config.h
 * @brief Enables legacy throwing and future-based APIs where their runtime is available.
 */

#ifndef XOS_LANHELLO_API_CONFIG_H
#define XOS_LANHELLO_API_CONFIG_H

#if !defined(XOS_LANHELLO_PORTABLE_ONLY) && !defined(__wasi__) && !defined(__EMSCRIPTEN__)
#define XOS_LANHELLO_LEGACY_API
#endif

#endif  // XOS_LANHELLO_API_CONFIG_H
