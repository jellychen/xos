/**
 * @file boot-system.h
 * @brief Physical reservation containing the immutable system image on QEMU virt.
 */

#ifndef MINIOS_ARCH_ARM64_BOOT_SYSTEM_H
#define MINIOS_ARCH_ARM64_BOOT_SYSTEM_H

#include <stddef.h>
#include <stdint.h>

namespace XOS::MiniOS::Detail {

/*
 * Shared with the QEMU loader and linker; the whole slot maps privileged read-only and NX.
 */
constexpr uintptr_t kBootSystemBase     = MINIOS_SYSTEM_BASE;
constexpr size_t    kBootSystemCapacity = MINIOS_SYSTEM_CAPACITY;

}  // namespace XOS::MiniOS::Detail

#endif
