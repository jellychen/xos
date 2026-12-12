/**
 * @file dlfcn.h
 * @brief Local loading of independent AArch64 shared libraries.
 */
#ifndef MINIOS_USER_DLFCN_H
#define MINIOS_USER_DLFCN_H
#include "user/include/features.h"

#define RTLD_LOCAL 0
#define RTLD_NOW 2

MINIOS_POSIX_BEGIN
/** @brief Maps and eagerly relocates an independent shared object by path. */
void* dlopen(const char* path, int flags) MINIOS_POSIX_NOEXCEPT;
/** @brief Resolves a defined, visible object or function within this library. */
void* dlsym(void* handle, const char* name) MINIOS_POSIX_NOEXCEPT;
/** @brief Drops a reference and unmaps the final instance. */
int dlclose(void* handle) MINIOS_POSIX_NOEXCEPT;
/** @brief Returns and clears the calling thread's outstanding loader error. */
char* dlerror(void) MINIOS_POSIX_NOEXCEPT;
MINIOS_POSIX_END
#endif
