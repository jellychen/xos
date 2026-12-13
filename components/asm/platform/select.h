/**
 * @file select.h
 * @brief Chooses a memory policy using target OS and ABI macros.
 */

#ifndef XOS_ASM_PLATFORM_SELECT_H
#define XOS_ASM_PLATFORM_SELECT_H

#if defined(__APPLE__)
#include <TargetConditionals.h>
#endif

/*
 * Authenticated or descriptor-based entries need a separate ABI implementation.
 */
#if defined(XOS_ASM_STUB) || defined(__arm64e__) || defined(_M_ARM64EC) || defined(__ia64__) || \
    defined(__hppa__) || (defined(__powerpc64__) && (!defined(_CALL_ELF) || _CALL_ELF != 2))
#include "generic/memory.h"
#elif defined(__wasi__)
#include "wasi/memory.h"
#elif defined(__EMSCRIPTEN__)
#include "emscripten/memory.h"
#elif defined(__APPLE__) && TARGET_OS_WATCH
#include "watchos/memory.h"
#elif defined(__APPLE__) && TARGET_OS_TV
#include "tvos/memory.h"
#elif defined(__APPLE__) && defined(TARGET_OS_VISION) && TARGET_OS_VISION
#include "visionos/memory.h"
#elif defined(__APPLE__) && defined(XOS_ASM_IPADOS)
#include "ipados/memory.h"
#elif defined(__APPLE__) && TARGET_OS_OSX && !TARGET_OS_MACCATALYST
#include "macos/memory.h"
#elif defined(__APPLE__)
#include "ios/memory.h"
#elif defined(__CYGWIN__)
#include "cygwin/memory.h"
#elif defined(_WIN32)
#include "windows/memory.h"
#elif defined(XOS_ASM_OPENHARMONY)
#include "openharmony/memory.h"
#elif defined(__OHOS__) || defined(XOS_ASM_HARMONYOS)
#include "harmonyos/memory.h"
#elif defined(XOS_ASM_WEAR_OS)
#include "wear-os/memory.h"
#elif defined(__ANDROID__)
#include "android/memory.h"
#elif defined(__linux__)
#include "linux/memory.h"
#elif defined(__DragonFly__)
#include "dragonfly-bsd/memory.h"
#elif defined(__FreeBSD__)
#include "freebsd/memory.h"
#elif defined(__NetBSD__)
#include "netbsd/memory.h"
#elif defined(__OpenBSD__)
#include "openbsd/memory.h"
#elif defined(__bsdi__) || defined(__BSD__) || defined(XOS_ASM_BSD)
#include "bsd/memory.h"
#elif defined(__sun)
#include "solaris/memory.h"
#elif defined(_AIX)
#include "aix/memory.h"
#elif defined(__HAIKU__)
#include "haiku/memory.h"
#else
#include "generic/memory.h"
#endif

#endif
