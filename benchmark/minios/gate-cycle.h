/**
 * @file gate-cycle.h
 * @brief Native semaphore publication, lookup and detached handle workload.
 */

#ifndef MINIOS_BENCHMARK_GATE_CYCLE_H
#define MINIOS_BENCHMARK_GATE_CYCLE_H

#include "user/include/errno.h"
#include "user/include/fcntl.h"
#include "user/include/semaphore.h"
#include "user/include/unistd.h"

namespace {

/**
 * @brief Checks a complete create, reopen, unlink, token exchange and last close.
 */
void NamedSemaphoreCycle() noexcept {
    constexpr char name[] = "/gate-cycle";
    auto*          gate   = sem_open(name, O_CREAT | O_EXCL, 0600u, 1u);
    if (!gate || sem_open(name, 0) != gate || sem_wait(gate) || sem_unlink(name) ||
        sem_close(gate) || sem_post(gate) || sem_trywait(gate) || sem_trywait(gate) != -1 ||
        errno != EAGAIN || sem_close(gate)) {
        _exit(197);
    }
}

}  // namespace

#endif
