/**
 * @file pipe-descriptors.h
 * @brief Allocates close-on-exec descriptors for pipes shared with child setup.
 */

#ifndef COMMON_PROCESS_BACKEND_POSIX_PIPE_DESCRIPTORS_H
#define COMMON_PROCESS_BACKEND_POSIX_PIPE_DESCRIPTORS_H

#include <mutex>

namespace XOS::Common::Detail {

/**
 * @brief True when pipe creation can set close-on-exec atomically on this platform.
 */
#if defined(__linux__) || defined(__FreeBSD__) || defined(__OpenBSD__) || defined(__NetBSD__) || \
    defined(__DragonFly__)
inline constexpr bool kAtomicProcessPipe = true;
#else
inline constexpr bool kAtomicProcessPipe = false;
#endif

/**
 * @brief Coordinate child creation with descriptor setup when pipe creation is not atomic.
 * @return Mutex shared by Common's POSIX launch and pipe setup paths.
 */
[[nodiscard]] std::mutex& ProcessLaunchMutex() noexcept;

/**
 * @brief Create both ends of a blocking pipe outside stdin, stdout, and stderr.
 * @param output Two descriptors in read, write order.
 * @return Zero or a native error. Failure leaves no owned descriptors.
 */
[[nodiscard]] int CreateProcessPipeDescriptors(int (&output)[2]) noexcept;

}  // namespace XOS::Common::Detail

#endif  // COMMON_PROCESS_BACKEND_POSIX_PIPE_DESCRIPTORS_H
