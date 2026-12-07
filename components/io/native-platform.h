/**
 * @file native-platform.h
 * @brief Identifies native descriptor and signal capabilities shared by I/O and its tests.
 */

#ifndef NXR_IO_NATIVE_PLATFORM_H
#define NXR_IO_NATIVE_PLATFORM_H

// Cygwin and MSYS expose POSIX descriptors even if the compiler also defines _WIN32.
#if defined(_WIN32) && !defined(__CYGWIN__) && !defined(__MSYS__)
#define NXR_IO_WINDOWS_CRT
#endif

// WebAssembly filesystem runtimes report write errors without delivering POSIX signals.
#if !defined(NXR_IO_WINDOWS_CRT) && !defined(__wasi__) && !defined(__EMSCRIPTEN__)
#define NXR_IO_POSIX_SIGNALS
#endif

#endif  // NXR_IO_NATIVE_PLATFORM_H
