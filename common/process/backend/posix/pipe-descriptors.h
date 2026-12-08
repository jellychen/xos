/**
 * @file pipe-descriptors.h
 * @brief Allocates close-on-exec descriptors for pipes shared with child setup.
 */

#ifndef COMMON_PROCESS_BACKEND_POSIX_PIPE_DESCRIPTORS_H
#define COMMON_PROCESS_BACKEND_POSIX_PIPE_DESCRIPTORS_H

namespace XOS::Common::Detail {

/**
 * @brief Create both ends of a blocking pipe outside stdin, stdout, and stderr.
 * @param output Two descriptors in read, write order.
 * @return Zero or a native error. Failure leaves no owned descriptors.
 */
[[nodiscard]] int CreateProcessPipeDescriptors(int (&output)[2]) noexcept;

}  // namespace XOS::Common::Detail

#endif  // COMMON_PROCESS_BACKEND_POSIX_PIPE_DESCRIPTORS_H
