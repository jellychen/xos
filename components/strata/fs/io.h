/**
 * @file io.h
 * @brief Descriptor validation, atomic appends and sparse range transfers.
 */

#ifndef STRATA_FS_IO_H
#define STRATA_FS_IO_H

#include "engine.h"

#include <fcntl.h>

namespace XOS::Strata::Detail {

/**
 * @brief Determine whether a descriptor forbids deferred mutation.
 * @param flags Host open flags.
 * @return True for synchronous file or data writes.
 */
inline bool Synchronous([[maybe_unused]] int flags) noexcept {
#ifdef O_SYNC
    if (flags & O_SYNC) {
        return true;
    }
#endif
#ifdef O_DSYNC
    if (flags & O_DSYNC) {
        return true;
    }
#endif
    return false;
}

/**
 * @brief Resolve a descriptor while holding the engine mutex.
 * @param engine Locked storage state borrowed for this operation.
 * @param fd Open private descriptor owned by this volume.
 * @return Borrowed description valid while the lock and handle are held.
 */
Handle* Lookup(Engine& engine, int fd);

/**
 * @brief Route an operation across page boundaries using a single revision.
 * @param engine Locked storage state borrowed for this operation.
 * @param fd Open private descriptor owned by this volume.
 * @param output Destination buffer for reads, null during writes.
 * @param input Borrowed write source, null on reads.
 * @param count Requested byte count.
 * @param offset Nonnegative stream offset in bytes.
 * @param writing True to write input bytes, false to read them.
 * @param positioned True to use offset without advancing the descriptor cursor.
 * @return Transferred byte count.
 */
Number Transfer(
    Engine&     engine,
    int         fd,
    void*       output,
    const void* input,
    std::size_t count,
    Number      offset,
    bool        writing,
    bool        positioned);
}

#endif
