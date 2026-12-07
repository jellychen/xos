/**
 * @file sequence-token.h
 * @brief Identifies a logical task sequence or the lifetime of an unsequenced thread.
 */

#ifndef COMMON_THREAD_SEQUENCE_TOKEN_H
#define COMMON_THREAD_SEQUENCE_TOKEN_H

#include <cstdint>

namespace XOS::Common::Detail {

/**
 * @brief Allocate a nonzero identity that cannot be reused by another execution context.
 * @return New process-local token.
 */
[[nodiscard]] std::uint64_t AllocateSequenceToken() noexcept;

/**
 * @brief Identify the lifetime of the current physical thread.
 * @return Unique token independent of any logical task sequence running on the thread.
 */
[[nodiscard]] std::uint64_t CurrentThreadToken() noexcept;

/**
 * @brief Identify the current serial task sequence, or the current thread outside one.
 * @return Token that remains stable when a sequence migrates to another worker.
 */
[[nodiscard]] std::uint64_t CurrentSequenceToken() noexcept;

}  // namespace XOS::Common::Detail

#endif  // COMMON_THREAD_SEQUENCE_TOKEN_H
