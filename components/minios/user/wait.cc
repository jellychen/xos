/**
 * @file wait.cc
 * @brief Common wait entry point for all native user ABIs.
 */

#include "user/include/sys/wait.h"

/**
 * @brief Waits for the termination of any child.
 * @param status Optional destination for the encoded exit status.
 * @return Reaped child PID or minus one with errno set.
 */
extern "C" pid_t wait(int* status) noexcept {
    return waitpid(-1, status, 0);
}
