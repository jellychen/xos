/**
 * @file locked-stream.h
 * @brief Shared cancellation-safe ownership of byte and wide streams.
 */

#ifndef MINIOS_USER_LOCKED_STREAM_H
#define MINIOS_USER_LOCKED_STREAM_H

#include "user/file-stream.h"
#include "user/include/pthread.h"

namespace XOS::MiniOS::Detail {

/**
 * @brief Releases the stream on cancellation at a descriptor operation.
 * @param object Stream locked by the current thread.
 */
inline void ReleaseStream(void* object) noexcept {
    funlockfile(static_cast<FILE*>(object));
}

/**
 * @brief Runs one complete operation under the recursive stream lock.
 * @param stream Live handle owned by the caller.
 * @param action Operation returning a scalar result.
 * @return Result of the operation with the lock released.
 */
template <typename Action>
auto Locked(FILE* stream, Action action) noexcept {
    flockfile(stream);
    MiniOSCleanup cleanup{ReleaseStream, stream, nullptr};
    MiniOSPushCleanup(&cleanup);
    const auto result = action();
    MiniOSPopCleanup(1);
    return result;
}

}  // namespace XOS::MiniOS::Detail

#endif
