/**
 * @file semaphore.h
 * @brief Native named semaphore creation flags and shared token layout.
 */

#ifndef MINIOS_ABI_SEMAPHORE_H
#define MINIOS_ABI_SEMAPHORE_H

#include "user/include/semaphore.h"

namespace XOS::MiniOS::Abi {

/*
 * The three-register syscall gate carries the mode alongside the open flags.
 * An absent mode tag preserves the original native creation convention.
 */
constexpr unsigned kSemaphoreModeShift   = 20;
constexpr unsigned kSemaphoreModeMask    = 0777u << kSemaphoreModeShift;
constexpr unsigned kSemaphoreModePresent = 1u << 29;

/**
 * @brief Writes the initial token count and process-sharing bit before publication.
 * @param semaphore Fresh storage with no outstanding accesses.
 * @param shared Whether waiters use the backing frame as their key.
 * @param value Validated count bounded by SEM_VALUE_MAX.
 */
inline void InitializeSemaphore(sem_t& semaphore, bool shared, unsigned value) noexcept {
#if UINTPTR_MAX == UINT32_MAX
    semaphore = {value, shared ? uint32_t{1} << 31 : 0};
#else
    semaphore = {value | (shared ? uint64_t{1} << 63 : 0)};
#endif
}

}  // namespace XOS::MiniOS::Abi

#endif
