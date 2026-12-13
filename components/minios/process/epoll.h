/**
 * @file epoll.h
 * @brief Readiness subscriptions keyed by descriptor number and open description.
 */

#ifndef MINIOS_PROCESS_EPOLL_H
#define MINIOS_PROCESS_EPOLL_H

#include "abi/syscall.h"
#include "process/descriptor.h"

namespace XOS::MiniOS::Detail {

struct Thread;
struct WaitQueue;

/**
 * @brief Processes compatibility EPIOCSPARAMS and EPIOCGPARAMS requests.
 */
int ControlEpollPolling(
    Process&         process,
    OpenDescription& file,
    unsigned         request,
    uintptr_t        address) noexcept;

/**
 * @brief Returns the private waiter queue for an epoll description.
 */
WaitQueue& EpollWaitQueue(OpenDescription& file) noexcept;

/**
 * @brief Executes native and translated compatibility epoll system calls.
 */
int DispatchEpoll(Thread& thread, Abi::Syscall call, const uint64_t* args) noexcept;

/**
 * @brief Queries any open description, independently of a process's descriptor table.
 */
uint16_t DescriptionEvents(OpenDescription& file, uint16_t requested, bool& armConsole) noexcept;

/**
 * @brief Returns readiness of an epoll descriptor for poll and nested epoll.
 */
uint16_t EpollEvents(OpenDescription& file, bool& armConsole) noexcept;

/**
 * @brief Publishes readiness changes from a specific I/O source.
 */
void NotifyReadiness(OpenDescription& file, uint16_t events) noexcept;

/**
 * @brief Propagates a change to epoll observers only.
 */
void PublishEpoll(OpenDescription& file, uint16_t events) noexcept;

/**
 * @brief Drops weak subscriptions before the final release of a description.
 */
void ForgetEpoll(OpenDescription& file) noexcept;

/**
 * @brief Resamples peripheral sources after device or network activity.
 */
void RefreshPeripheralEvents() noexcept;
}  // namespace XOS::MiniOS::Detail

#endif
