/**
 * @file thread-word.h
 * @brief Internal private and shared wait and wake calls for native pthreads.
 */

#ifndef MINIOS_USER_THREAD_WORD_H
#define MINIOS_USER_THREAD_WORD_H

#include "user/include/time.h"

#include <stdint.h>

namespace XOS::MiniOS::User {

/**
 * @brief Waits if a word still holds the expected value.
 * @param word Naturally aligned user word.
 * @param expected Value to compare before parking.
 * @param deadline Absolute expiration time, or null.
 * @param clock Clock of the optional deadline.
 * @param shared Match the mapped word across processes.
 * @param cancellable Allow thread cancellation while parked.
 * @return Zero after a wake or a positive error number.
 */
int WaitThreadWord(
    const uint32_t* word,
    uint32_t        expected,
    const timespec* deadline,
    clockid_t       clock,
    bool            shared      = false,
    bool            cancellable = false) noexcept;

/**
 * @brief Notifies up to count waiters on the selected word.
 * @param word Naturally aligned user word.
 * @param count Maximum number of threads to wake.
 * @param shared Match the mapped word across processes.
 */
void WakeThreadWord(const uint32_t* word, unsigned count, bool shared = false) noexcept;

}  // namespace XOS::MiniOS::User

#endif
