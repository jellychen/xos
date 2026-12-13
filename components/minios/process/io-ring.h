/**
 * @file io-ring.h
 * @brief Mapped I/O queue lifecycle and asynchronous poll completion.
 */

#ifndef MINIOS_PROCESS_IO_RING_H
#define MINIOS_PROCESS_IO_RING_H

#include <stdint.h>

namespace XOS::MiniOS::Detail {

struct Process;
struct Thread;
struct WaitQueue;
struct OpenDescription;

/**
 * @brief Creates a ring and publishes its ABI layout.
 */
[[nodiscard]] int CreateRing(Process& process, uint64_t count, uintptr_t output) noexcept;

/**
 * @brief Registers or unregisters writable ranges or a completion counter in a ring.
 * @param process Calling address space owner.
 * @param args Ring descriptor, operation, vector address and count.
 * @return Zero or negative error.
 */
[[nodiscard]] int RegisterRing(Process& process, const uint64_t* args) noexcept;

/**
 * @brief Maps a shared ring region into the caller.
 */
[[nodiscard]] int64_t MapRing(Process& process, const uint64_t* args) noexcept;

/**
 * @brief Submits operations or resumes a completion wait.
 */
[[nodiscard]] int EnterRing(Thread& thread, const uint64_t* args, bool retry) noexcept;

/**
 * @brief Borrows this ring's private completion wait queue.
 */
WaitQueue& RingWaitQueue(OpenDescription& file) noexcept;

/**
 * @brief Returns poll readiness for the ring descriptor.
 */
[[nodiscard]] uint16_t RingEvents(OpenDescription& file) noexcept;

/**
 * @brief Marks a changed source for deferred service without entering the I/O path.
 * @param file Open description publishing a change.
 */
void NotifyRingSource(OpenDescription& file) noexcept;

/**
 * @brief Drains changed sources and samples devices without explicit notifications.
 */
void RefreshRingPolls() noexcept;

/**
 * @brief Returns remote user contexts before a deferred operation writes user memory.
 */
void PrepareRingTransfer(Process& process) noexcept;

/**
 * @brief Cancels pending requests before replacing the submitting address space.
 */
void ForgetRingOwner(Process& process) noexcept;

/**
 * @brief Cancels outstanding polls before a target's final release.
 */
void ForgetRingSource(OpenDescription& file) noexcept;

}  // namespace XOS::MiniOS::Detail

#endif
