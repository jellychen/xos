/**
 * @file native-platform.h
 * @brief Identifies native descriptor and signal capabilities shared by I/O and its tests.
 */

#ifndef NXR_IO_NATIVE_PLATFORM_H
#define NXR_IO_NATIVE_PLATFORM_H

/*
 * A generic cross build must not inherit the build host's descriptor API.
 * Cygwin and MSYS supply POSIX descriptors even when _WIN32 is defined.
 */
#ifndef NXR_IO_GENERIC
#if defined(NXR_IO_PROBED_POSIX)
#define NXR_IO_POSIX_SIGNALS
#elif !__has_include(<fcntl.h>) || !__has_include(<sys/stat.h>)
#define NXR_IO_GENERIC
#elif (defined(__wasi__) || defined(__EMSCRIPTEN__)) && __has_include(<unistd.h>)
#define NXR_IO_WASM_FILES
#elif defined(__wasm__)
#define NXR_IO_GENERIC
#elif defined(_WIN32) && !defined(__CYGWIN__) && !defined(__MSYS__)
#if __has_include(<windows.h>) && __has_include(<io.h>)
#define NXR_IO_WINDOWS_CRT
#else
#define NXR_IO_GENERIC
#endif
#elif (                                                                                      \
    defined(__APPLE__) || defined(__linux__) || defined(__ANDROID__) || defined(__OHOS__) || \
    defined(__HARMONYOS__) || defined(__FreeBSD__) || defined(__NetBSD__) ||                 \
    defined(__OpenBSD__) || defined(__DragonFly__) || defined(__bsdi__) || defined(BSD) ||   \
    defined(__sun) || defined(_AIX) || defined(__HAIKU__) || defined(__CYGWIN__) ||          \
    defined(__MSYS__)) &&                                                                    \
    __has_include(<unistd.h>) && __has_include(<pthread.h>) && __has_include(<signal.h>)
#define NXR_IO_POSIX_SIGNALS
#else
#define NXR_IO_GENERIC
#endif
#endif

#endif  // NXR_IO_NATIVE_PLATFORM_H
