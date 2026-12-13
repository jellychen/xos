/**
 * @file io-wait.cc
 * @brief Constant-time enrollment and cancellation for descriptor readiness waits.
 */

#include "process/io-wait.h"

#include "process/epoll.h"

#include "process/ready-queue.h"
#include "process/thread.h"

namespace XOS::MiniOS::Detail {

namespace {

/*
 * The boot CPU serializes readiness checks, enqueueing and event delivery.
 */
constinit WaitQueue g_deviceIo{};
constinit WaitQueue g_multiplexedIo{};
constinit WaitQueue g_displayIo{};

}  // namespace

/**
 * @brief Borrows the queue for generic device waits.
 * @return Device wait queue.
 */
WaitQueue& DeviceIoWaitQueue() noexcept {
    return g_deviceIo;
}

/**
 * @brief Separates display event consumers from unrelated blocking transfers.
 * @return Boot CPU display wait queue.
 */
WaitQueue& DisplayIoWaitQueue() noexcept {
    return g_displayIo;
}

/**
 * @brief Borrows the queue for waits that can span several descriptors.
 * @return Poll and select wait queue.
 */
WaitQueue& MultiplexedIoWaitQueue() noexcept {
    return g_multiplexedIo;
}

/**
 * @brief Enqueues a thread after checking a resource on the same kernel CPU.
 * @param thread Caller with a saved restart context.
 * @param queue Queue to append to.
 * @param fd Direct wait's descriptor number, or UINT64_MAX for generic waits.
 */
void ParkIo(Thread& thread, WaitQueue& queue, uint64_t fd) noexcept {
    ParkOnQueue(thread, queue, ThreadState::IO, fd);
}

/**
 * @brief Makes eligible waiters runnable while preserving the others' queue positions.
 * @param queue Queue receiving an event.
 * @param process Optional process whose descriptor table changed.
 * @param fd Optional slot within that process.
 */
void WakeIoWaiters(WaitQueue& queue, const Process* process, uint64_t fd) noexcept {
    for (Thread* waiter = queue.first_; waiter != nullptr;) {
        Thread* next = waiter->wait_next_;
        if ((process == nullptr || waiter->process_ == process) &&
            (fd == UINT64_MAX || waiter->wait_key_ == fd)) {
            SetThreadState(*waiter, ThreadState::RUNNABLE);
        }
        waiter = next;
    }
}

/**
 * @brief Retries device and multiplexed waits after a general descriptor event.
 * @param process Optional owner to limit wakeups to one descriptor table.
 */
void WakeIo(const Process* process) noexcept {
#if MINIOS_MODULE_epoll
    RefreshPeripheralEvents();
#endif
    WakeIoWaiters(g_deviceIo, process);
    WakeIoWaiters(g_multiplexedIo, process);
    WakeIoWaiters(g_displayIo, process);
}

}  // namespace XOS::MiniOS::Detail
